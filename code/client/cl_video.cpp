/*
===========================================================================
Copyright (C) 2026 the OpenMoHAA team

This file is part of OpenMoHAA source code.

OpenMoHAA source code is free software; you can redistribute it
and/or modify it under the terms of the GNU General Public License as
published by the Free Software Foundation; either version 2 of the License,
or (at your option) any later version.

OpenMoHAA source code is distributed in the hope that it will be
useful, but WITHOUT ANY WARRANTY; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
GNU General Public License for more details.

You should have received a copy of the GNU General Public License
along with OpenMoHAA source code; if not, write to the Free Software
Foundation, Inc., 51 Franklin St, Fifth Floor, Boston, MA  02110-1301  USA
===========================================================================
*/

// cl_video.cpp: records what the game shows and plays into a video, through FFmpeg
//
// The pictures go through a pipe/socket to an FFmpeg that encodes them as they come:
// the renderer's readback thread writes them, as the GPU left them, so the game
// draws on meanwhile.
// The sound goes to a file, and a second FFmpeg puts the two together at the
// end: one that read both as they come could wait for sound while the game
// waits for it to take a picture.
//
// Frame n of a video begins n / fps seconds into it, and so do its sounds: the
// game's clock and the mixer follow the frames, whatever time these take.

#include "client.h"
#include "cl_video.h"
#include "omaha/snd_renderer.h"

#include <algorithm>
#include <atomic>
#include <iomanip>
#include <sstream>
#include <vector>

#ifdef _WIN32
#    ifndef WIN32_LEAN_AND_MEAN
#        define WIN32_LEAN_AND_MEAN
#    endif
#    ifndef NOMINMAX
#        define NOMINMAX
#    endif
#    include <windows.h>
#else
#    include <fcntl.h>
#    include <signal.h>
#    include <spawn.h>
#    include <sys/socket.h>
#    include <sys/wait.h>
#    include <unistd.h>
extern char **environ;
#endif

static cvar_t *cl_videoFps;
static cvar_t *cl_videoFFmpeg;
static cvar_t *cl_videoOptions;
static cvar_t *cl_videoSoundOptions;

static struct {
    std::string       file; // in the game's folder, "" when not recording
    std::string       path;
    std::string       picturePath; // the video without its sound
    int               fps;
    int               width, height;
    int               rate, channels; // of the sound, rate 0 for none
    int               frames;
    bool              taking;  // the frame being drawn
    std::atomic<int>  written; // frames, by the readback thread
    std::atomic<bool> failed;
#ifdef _WIN32
    HANDLE            pipe;
    HANDLE            ffmpeg;
    HANDLE            messages; // FFmpeg's
    HANDLE            sound;
    bool              soundFailed;
#else
    int               socket;
    pid_t             ffmpeg;
    FILE             *messages; // FFmpeg's
    FILE             *sound;
#endif
} video;

void CL_VideoInit(void)
{
    cl_videoFps = Cvar_Get("cl_videoFps", "60", CVAR_ARCHIVE);
    Cvar_CheckRange(cl_videoFps, 1, 1000, qtrue);
    cl_videoFFmpeg = Cvar_Get("cl_videoFFmpeg", "ffmpeg", CVAR_ARCHIVE | CVAR_PROTECTED);
    // how it encodes the pictures and the sound
    cl_videoOptions = Cvar_Get(
        "cl_videoOptions", "-c:v libx264 -preset medium -crf 20 -pix_fmt yuv420p", CVAR_ARCHIVE | CVAR_PROTECTED
    );
    cl_videoSoundOptions = Cvar_Get("cl_videoSoundOptions", "-c:a aac -b:a 192k", CVAR_ARCHIVE | CVAR_PROTECTED);
#ifdef _WIN32
    video.pipe     = INVALID_HANDLE_VALUE;
    video.ffmpeg   = NULL;
    video.messages = INVALID_HANDLE_VALUE;
    video.sound    = INVALID_HANDLE_VALUE;
#else
    video.socket = -1;
#endif
}

// separated by spaces, with ' around one that has some
static void CL_VideoAddOptions(std::vector<std::string>& args, const cvar_t *options)
{
    std::istringstream in(options->string);
    std::string        option;

    while (in >> std::quoted(option, '\'')) {
        args.push_back(option);
    }
}

#ifdef _WIN32

static std::wstring CL_VideoWide(const std::string& text)
{
    if (text.empty()) {
        return {};
    }
    int len = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.data(), (int)text.size(), NULL, 0);
    UINT cp = CP_UTF8;
    if (len <= 0) {
        cp  = CP_ACP;
        len = MultiByteToWideChar(cp, 0, text.data(), (int)text.size(), NULL, 0);
    }
    if (len <= 0) {
        return {};
    }
    std::wstring wide(len, L'\0');
    MultiByteToWideChar(cp, cp == CP_UTF8 ? MB_ERR_INVALID_CHARS : 0, text.data(), (int)text.size(), &wide[0], len);
    return wide;
}

static std::string CL_VideoWinError(DWORD err)
{
    char *msg = NULL;
    DWORD len = FormatMessageA(
        FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS,
        NULL,
        err,
        0,
        (LPSTR)&msg,
        0,
        NULL
    );
    std::string result = len && msg ? std::string(msg, len) : va("Windows error %lu", (unsigned long)err);
    if (msg) {
        LocalFree(msg);
    }
    while (!result.empty() && (result.back() == '\r' || result.back() == '\n' || result.back() == ' ')) {
        result.pop_back();
    }
    return result;
}

static std::wstring CL_VideoQuoteArg(const std::wstring& arg)
{
    if (!arg.empty() && arg.find_first_of(L" \t\n\v\"") == std::wstring::npos) {
        return arg;
    }
    std::wstring out = L"\"";
    size_t       slashes = 0;
    for (wchar_t ch : arg) {
        if (ch == L'\\') {
            slashes++;
        } else if (ch == L'"') {
            out.append(slashes * 2 + 1, L'\\');
            out.push_back(L'"');
            slashes = 0;
        } else {
            out.append(slashes, L'\\');
            out.push_back(ch);
            slashes = 0;
        }
    }
    out.append(slashes * 2, L'\\');
    out.push_back(L'"');
    return out;
}

static HANDLE CL_VideoTempFile(void)
{
    wchar_t dir[MAX_PATH], name[MAX_PATH];

    if (!GetTempPathW(MAX_PATH, dir) || !GetTempFileNameW(dir, L"moh", 0, name)) {
        return INVALID_HANDLE_VALUE;
    }
    return CreateFileW(
        name,
        GENERIC_READ | GENERIC_WRITE,
        FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
        NULL,
        CREATE_ALWAYS,
        FILE_ATTRIBUTE_TEMPORARY | FILE_FLAG_DELETE_ON_CLOSE,
        NULL
    );
}

static void CL_VideoRemoveFile(const std::string& path)
{
    DeleteFileW(CL_VideoWide(path).c_str());
}

// runs FFmpeg reading input, which is closed here
static std::string CL_VideoRun(const std::vector<std::string>& args, HANDLE input)
{
    std::wstring cmd = CL_VideoQuoteArg(CL_VideoWide(cl_videoFFmpeg->string));
    for (const char *arg : {"-y", "-nostdin", "-loglevel", "error"}) {
        cmd += L' ';
        cmd += CL_VideoQuoteArg(CL_VideoWide(arg));
    }
    for (const std::string& arg : args) {
        cmd += L' ';
        cmd += CL_VideoQuoteArg(CL_VideoWide(arg));
    }

    HANDLE msgDup = INVALID_HANDLE_VALUE;
    if (!DuplicateHandle(
            GetCurrentProcess(),
            video.messages,
            GetCurrentProcess(),
            &msgDup,
            0,
            TRUE,
            DUPLICATE_SAME_ACCESS
        )) {
        const DWORD err = GetLastError();
        CloseHandle(input);
        return va("Couldn't run %s: %s", cl_videoFFmpeg->string, CL_VideoWinError(err).c_str());
    }

    STARTUPINFOW        si = {};
    PROCESS_INFORMATION pi = {};
    si.cb         = sizeof(si);
    si.dwFlags    = STARTF_USESTDHANDLES;
    si.hStdInput  = input;
    si.hStdOutput = msgDup;
    si.hStdError  = msgDup;

    std::vector<wchar_t> mutableCmd(cmd.begin(), cmd.end());
    mutableCmd.push_back(L'\0');

    const BOOL ok = CreateProcessW(
        NULL, mutableCmd.data(), NULL, NULL, TRUE, CREATE_NO_WINDOW, NULL, NULL, &si, &pi
    );
    const DWORD err = ok ? 0 : GetLastError();
    CloseHandle(input);
    CloseHandle(msgDup);
    if (!ok) {
        return va("Couldn't run %s: %s", cl_videoFFmpeg->string, CL_VideoWinError(err).c_str());
    }
    CloseHandle(pi.hThread);
    video.ffmpeg = pi.hProcess;
    return "";
}

// waits for FFmpeg to end; how it failed is told with the last of what it said
static std::string CL_VideoWait(void)
{
    DWORD code = 1;

    WaitForSingleObject(video.ffmpeg, INFINITE);
    GetExitCodeProcess(video.ffmpeg, &code);
    CloseHandle(video.ffmpeg);
    video.ffmpeg = NULL;
    if (!code) {
        return "";
    }

    LARGE_INTEGER size = {};
    std::string   last;
    if (GetFileSizeEx(video.messages, &size) && size.QuadPart > 0) {
        const DWORD   take = size.QuadPart < 1000 ? (DWORD)size.QuadPart : 1000;
        LARGE_INTEGER pos;
        pos.QuadPart = size.QuadPart - take;
        if (SetFilePointerEx(video.messages, pos, NULL, FILE_BEGIN)) {
            char  said[1000];
            DWORD got = 0;
            if (ReadFile(video.messages, said, take, &got, NULL)) {
                last.assign(said, got);
            }
        }
    }
    while (!last.empty() && (last.back() == '\n' || last.back() == '\r')) {
        last.pop_back();
    }
    return va("FFmpeg failed with code %lu. %s", (unsigned long)code, last.c_str());
}

static std::string CL_VideoRunEncoder(void)
{
    std::vector<std::string> args = {
        "-f", "rawvideo", "-pix_fmt", re.VideoIsBlueFirst() ? "bgr0" : "rgb0", "-video_size",
        va("%dx%d", video.width, video.height), "-framerate", std::to_string(video.fps), "-i", "pipe:0"
    };
    CL_VideoAddOptions(args, cl_videoOptions);
    args.push_back(video.picturePath);

    SECURITY_ATTRIBUTES sa = {sizeof(sa), NULL, TRUE};
    HANDLE              readEnd = INVALID_HANDLE_VALUE, writeEnd = INVALID_HANDLE_VALUE;
    // large buffer so an 8 MB raw frame transfers without unnecessary stalls
    if (!CreatePipe(&readEnd, &writeEnd, &sa, 16 * 1024 * 1024)) {
        return va("Couldn't make a pipe: %s", CL_VideoWinError(GetLastError()).c_str());
    }
    SetHandleInformation(writeEnd, HANDLE_FLAG_INHERIT, 0); // or FFmpeg would never see it end

    const std::string error = CL_VideoRun(args, readEnd);
    if (!error.empty()) {
        CloseHandle(writeEnd);
        return error;
    }
    video.pipe = writeEnd;
    return "";
}

static std::string CL_VideoAddSound(void)
{
    if (!video.rate) {
        return MoveFileExW(
                   CL_VideoWide(video.picturePath).c_str(),
                   CL_VideoWide(video.path).c_str(),
                   MOVEFILE_REPLACE_EXISTING
               )
                 ? ""
                 : CL_VideoWinError(GetLastError());
    }
    if (video.soundFailed) {
        return "Couldn't keep the sound.";
    }

    LARGE_INTEGER zero = {};
    if (!SetFilePointerEx(video.sound, zero, NULL, FILE_BEGIN)) {
        return va("Couldn't read the sound: %s", CL_VideoWinError(GetLastError()).c_str());
    }
    HANDLE input = INVALID_HANDLE_VALUE;
    if (!DuplicateHandle(
            GetCurrentProcess(), video.sound, GetCurrentProcess(), &input, 0, TRUE, DUPLICATE_SAME_ACCESS
        )) {
        return va("Couldn't read the sound: %s", CL_VideoWinError(GetLastError()).c_str());
    }

    std::vector<std::string> args = {
        "-i", video.picturePath, "-f", "f32le", "-ar", std::to_string(video.rate), "-ac",
        std::to_string(video.channels), "-i", "pipe:0", "-c:v", "copy", "-ac", "2", "-movflags", "+faststart"
    };
    CL_VideoAddOptions(args, cl_videoSoundOptions);
    args.push_back(video.path);

    const std::string error = CL_VideoRun(args, input);
    return error.empty() ? CL_VideoWait() : error;
}

static void CL_VideoClose(void)
{
    if (video.pipe != INVALID_HANDLE_VALUE) {
        CloseHandle(video.pipe);
        video.pipe = INVALID_HANDLE_VALUE;
    }
    if (video.ffmpeg) {
        CloseHandle(video.ffmpeg);
        video.ffmpeg = NULL;
    }
    if (video.sound != INVALID_HANDLE_VALUE) {
        CloseHandle(video.sound);
        video.sound = INVALID_HANDLE_VALUE;
    }
    if (video.messages != INVALID_HANDLE_VALUE) {
        CloseHandle(video.messages);
        video.messages = INVALID_HANDLE_VALUE;
    }
    video.file.clear();
}

#else

static void CL_VideoRemoveFile(const std::string& path)
{
    remove(path.c_str());
}

// runs FFmpeg reading input, which is closed here
static std::string CL_VideoRun(const std::vector<std::string>& args, int input)
{
    std::vector<char *>        argv = {cl_videoFFmpeg->string};
    posix_spawn_file_actions_t files;
    int                        error;

    for (const char *arg : {"-y", "-nostdin", "-loglevel", "error"}) {
        argv.push_back((char *)arg);
    }
    for (const std::string& arg : args) {
        argv.push_back((char *)arg.c_str());
    }
    argv.push_back(NULL);

    posix_spawn_file_actions_init(&files);
    posix_spawn_file_actions_adddup2(&files, input, STDIN_FILENO);
    posix_spawn_file_actions_adddup2(&files, fileno(video.messages), STDOUT_FILENO);
    posix_spawn_file_actions_adddup2(&files, fileno(video.messages), STDERR_FILENO);
    error = posix_spawnp(&video.ffmpeg, argv[0], &files, NULL, argv.data(), environ);
    posix_spawn_file_actions_destroy(&files);
    close(input);
    return error ? va("Couldn't run %s: %s", argv[0], strerror(error)) : "";
}

// waits for FFmpeg to end; how it failed is told with the last of what it said
static std::string CL_VideoWait(void)
{
    char said[1000];
    int  status;

    while (waitpid(video.ffmpeg, &status, 0) < 0 && errno == EINTR) {
    }
    if (WIFEXITED(status) && !WEXITSTATUS(status)) {
        return "";
    }

    fseek(video.messages, 0, SEEK_END);
    fseek(video.messages, -std::min(ftell(video.messages), (long)sizeof(said)), SEEK_END);

    std::string last(said, fread(said, 1, sizeof(said), video.messages));

    last.erase(last.find_last_not_of('\n') + 1);
    if (WIFSIGNALED(status)) {
        return va("FFmpeg was ended by signal %d. %s", WTERMSIG(status), last.c_str());
    }
    return va("FFmpeg failed with code %d. %s", WEXITSTATUS(status), last.c_str());
}

static std::string CL_VideoRunEncoder(void)
{
    std::vector<std::string> args = {
        "-f", "rawvideo", "-pix_fmt", re.VideoIsBlueFirst() ? "bgr0" : "rgb0", "-video_size",
        va("%dx%d", video.width, video.height), "-framerate", std::to_string(video.fps), "-i", "pipe:0"
    };
    std::string error;
    int         ends[2];

    CL_VideoAddOptions(args, cl_videoOptions);
    args.push_back(video.picturePath);

    // not a pipe: only one of its ends can copy at a time, and a picture is 8 MB
    if (socketpair(AF_UNIX, SOCK_STREAM, 0, ends)) {
        return va("Couldn't make a socket: %s", strerror(errno));
    }
    fcntl(ends[1], F_SETFD, FD_CLOEXEC); // or FFmpeg would never see it end
    signal(SIGPIPE, SIG_IGN); // FFmpeg ending early is an error to tell, not the game's end

    error        = CL_VideoRun(args, ends[0]);
    video.socket = ends[1];
    if (!error.empty()) {
        close(video.socket);
        video.socket = -1;
    }
    return error;
}

static std::string CL_VideoAddSound(void)
{
    if (!video.rate) {
        return rename(video.picturePath.c_str(), video.path.c_str()) ? strerror(errno) : "";
    }
    if (fflush(video.sound) || ferror(video.sound)) {
        return va("Couldn't keep the sound: %s", strerror(errno));
    }

    const int input = dup(fileno(video.sound));
    lseek(input, 0, SEEK_SET);

    std::vector<std::string> args = {
        "-i", video.picturePath, "-f", "f32le", "-ar", std::to_string(video.rate), "-ac",
        std::to_string(video.channels), "-i", "pipe:0", "-c:v", "copy", "-ac", "2", "-movflags", "+faststart"
    };
    CL_VideoAddOptions(args, cl_videoSoundOptions);
    args.push_back(video.path);

    const std::string error = CL_VideoRun(args, input);
    return error.empty() ? CL_VideoWait() : error;
}

static void CL_VideoClose(void)
{
    if (video.sound) {
        fclose(video.sound);
        video.sound = NULL;
    }
    if (video.messages) {
        fclose(video.messages);
        video.messages = NULL;
    }
    video.file.clear();
}

#endif

std::string CL_VideoStart(const char *name)
{
    std::string error;

    if (!video.file.empty()) {
        return "Already recording " + video.file + ".";
    }
    if (FS_CheckDirTraversal(name)) {
        return std::string("Can't record into ") + name + ".";
    }

    video.path = FS_BuildOSPath(Cvar_VariableString("fs_homedatapath"), "", va("videos/%s", name));
    FS_CreatePath(video.path.c_str());
    video.picturePath = video.path + ".part.mp4";
    video.path += ".mp4";
    video.fps    = cl_videoFps->integer;
    video.width  = cls.glconfig.vidWidth;
    video.height = cls.glconfig.vidHeight;
    S_Omaha_MixFormat(&video.rate, &video.channels);
    video.frames  = 0;
    video.taking  = false;
    video.written = 0;
    video.failed  = false;

#ifdef _WIN32
    video.soundFailed = false;
    video.messages    = CL_VideoTempFile();
    video.sound       = CL_VideoTempFile();
    if (video.messages == INVALID_HANDLE_VALUE || video.sound == INVALID_HANDLE_VALUE) {
        error = va("Couldn't make a temporary file: %s", CL_VideoWinError(GetLastError()).c_str());
    } else {
        error = CL_VideoRunEncoder();
    }
#else
    // files without a name, gone once closed
    video.messages = tmpfile();
    video.sound    = tmpfile();
    if (!video.messages || !video.sound) {
        error = va("Couldn't make a temporary file: %s", strerror(errno));
    } else {
        error = CL_VideoRunEncoder();
    }
#endif

    if (error.empty()) {
        video.file = va("videos/%s.mp4", name);
    } else {
        CL_VideoClose();
    }
    return error;
}

std::string CL_VideoStop(void)
{
    std::string error;

    if (video.file.empty()) {
        return "";
    }

    if (video.taking) {
        video.frames--; // an error came before it was drawn
    }
    re.FlushReadbacks(); // the last frames
#ifdef _WIN32
    CloseHandle(video.pipe);
    video.pipe = INVALID_HANDLE_VALUE;
#else
    close(video.socket);
    video.socket = -1;
#endif
    error = CL_VideoWait();
    if (error.empty() && video.written != video.frames) {
        error = va("%d of %d frames were lost.", video.frames - video.written, video.frames);
    }
    if (error.empty() && !video.frames) {
        error = "Nothing played.";
    }
    if (error.empty()) {
        error = CL_VideoAddSound();
        if (!error.empty()) {
            CL_VideoRemoveFile(video.path);
            error += "\nIts pictures are in " + video.picturePath + ".";
        }
    } else {
        CL_VideoRemoveFile(video.picturePath);
    }
    if (error.empty()) {
        CL_VideoRemoveFile(video.picturePath);
        Com_Printf("Wrote %s, %d frames\n", video.file.c_str(), video.frames);
    } else {
        error = "Couldn't record " + video.file + ". " + error;
    }
    CL_VideoClose();
    return error;
}

const char *CL_VideoFile(void)
{
    return video.file.c_str();
}

bool CL_VideoFailed(void)
{
    return !video.file.empty() && video.failed;
}

int CL_VideoFrames(void)
{
    return video.frames;
}

// what the frames before frame n last, in units a second, rounded down
static int64_t CL_VideoLength(int n, int units)
{
    return (int64_t)n * units / video.fps;
}

int CL_VideoFrameMsec(void)
{
    return video.frames ? (int)(CL_VideoLength(video.frames, 1000) - CL_VideoLength(video.frames - 1, 1000)) : 0;
}

float CL_VideoRenderFraction(void)
{
    if (video.file.empty() || !video.frames) {
        return Com_RenderTimeFraction();
    }
    return (float)((video.frames - 1) * (int64_t)1000 % video.fps) / video.fps;
}

void CL_VideoTakeFrame(void)
{
    re.TakeVideoFrame(video.width, video.height);
    video.frames++;
    video.taking = true;
}

void CL_VideoTakeSound(void)
{
    if (!video.taking) {
        return;
    }
    video.taking = false;
    if (video.rate) {
        const int64_t      length = CL_VideoLength(video.frames, video.rate) - CL_VideoLength(video.frames - 1, video.rate);
        std::vector<float> samples(length * video.channels);

        S_Omaha_Mix(samples.data(), (int)length);
#ifdef _WIN32
        const char *at   = reinterpret_cast<const char *>(samples.data());
        size_t      left = samples.size() * sizeof(float);
        while (left > 0 && !video.soundFailed) {
            DWORD written = 0;
            if (!WriteFile(video.sound, at, (DWORD)left, &written, NULL) || !written) {
                video.soundFailed = true;
            } else {
                at += written;
                left -= written;
            }
        }
#else
        fwrite(samples.data(), sizeof(float), samples.size(), video.sound);
#endif
    }
}

void CL_VideoWriteFrame(const byte *pixels, int size)
{
#ifdef _WIN32
    while (size > 0 && !video.failed) {
        DWORD written = 0;
        if (WriteFile(video.pipe, pixels, (DWORD)size, &written, NULL) && written > 0) {
            pixels += written;
            size -= (int)written;
        } else {
            video.failed = true;
        }
    }
#else
    while (size > 0 && !video.failed) {
        const ssize_t written = write(video.socket, pixels, size);

        if (written >= 0) {
            pixels += written;
            size -= (int)written;
        } else if (errno != EINTR) {
            video.failed = true;
        }
    }
#endif
    video.written++;
}
