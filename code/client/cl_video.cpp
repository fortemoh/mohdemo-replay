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
// The pictures go through a socket to an FFmpeg that encodes them as they come:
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

#ifdef _WIN32

void CL_VideoInit(void) {}

std::string CL_VideoStart(const char *name)
{
    return "Videos are only recorded on Linux and macOS.";
}

std::string CL_VideoStop(void)
{
    return "";
}

const char *CL_VideoFile(void)
{
    return "";
}

bool CL_VideoFailed(void)
{
    return false;
}

int CL_VideoFrames(void)
{
    return 0;
}

int CL_VideoFrameMsec(void)
{
    return 0;
}

float CL_VideoRenderFraction(void)
{
    return Com_RenderTimeFraction();
}

void CL_VideoTakeFrame(void) {}

void CL_VideoTakeSound(void) {}

void CL_VideoWriteFrame(const byte *pixels, int size) {}

#else

#    include "omaha/snd_renderer.h"

#    include <fcntl.h>
#    include <signal.h>
#    include <spawn.h>
#    include <sys/socket.h>
#    include <sys/wait.h>
#    include <unistd.h>

#    include <algorithm>
#    include <atomic>
#    include <iomanip>
#    include <sstream>
#    include <vector>

extern char **environ;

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
    int               socket;
    pid_t             ffmpeg;
    FILE             *messages; // FFmpeg's
    FILE             *sound;
} video;

void CL_VideoInit(void)
{
    cl_videoFps = Cvar_Get("cl_videoFps", "60", CVAR_ARCHIVE);
    Cvar_CheckRange(cl_videoFps, 1, 1000, qtrue);
    cl_videoFFmpeg = Cvar_Get("cl_videoFFmpeg", "ffmpeg", CVAR_ARCHIVE | CVAR_PROTECTED);
    // how it encodes the pictures and the sound
    cl_videoOptions = Cvar_Get(
        "cl_videoOptions", "-c:v libx264 -preset faster -crf 20 -pix_fmt yuv420p", CVAR_ARCHIVE | CVAR_PROTECTED
    );
    cl_videoSoundOptions = Cvar_Get("cl_videoSoundOptions", "-c:a aac -b:a 192k", CVAR_ARCHIVE | CVAR_PROTECTED);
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

// separated by spaces, with ' around one that has some
static void CL_VideoAddOptions(std::vector<std::string>& args, const cvar_t *options)
{
    std::istringstream in(options->string);
    std::string        option;

    while (in >> std::quoted(option, '\'')) {
        args.push_back(option);
    }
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
        "-f", "rawvideo", "-pix_fmt", re.VideoIsBlueFirst() ? "bgr0" : "rgb0", "-video_size", va("%dx%d", video.width, video.height),
        "-framerate", std::to_string(video.fps), "-i", "pipe:0"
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

    error      = CL_VideoRun(args, ends[0]);
    video.socket = ends[1];
    if (!error.empty()) {
        close(video.socket);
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
    }
    if (video.messages) {
        fclose(video.messages);
    }
    video.file.clear();
}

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

    // files without a name, gone once closed
    video.messages = tmpfile();
    video.sound    = tmpfile();
    if (!video.messages || !video.sound) {
        error = va("Couldn't make a temporary file: %s", strerror(errno));
    } else {
        error = CL_VideoRunEncoder();
    }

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
    close(video.socket);
    video.socket = -1;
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
            remove(video.path.c_str());
            error += "\nIts pictures are in " + video.picturePath + ".";
        }
    } else {
        remove(video.picturePath.c_str());
    }
    if (error.empty()) {
        remove(video.picturePath.c_str());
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
        const int64_t length = CL_VideoLength(video.frames, video.rate) - CL_VideoLength(video.frames - 1, video.rate);
        std::vector<float> samples(length * video.channels);

        S_Omaha_Mix(samples.data(), (int)length);
        fwrite(samples.data(), sizeof(float), samples.size(), video.sound);
    }
}

void CL_VideoWriteFrame(const byte *pixels, int size)
{
    while (size > 0 && !video.failed) {
        const ssize_t written = write(video.socket, pixels, size);

        if (written >= 0) {
            pixels += written;
            size -= (int)written;
        } else if (errno != EINTR) {
            video.failed = true;
        }
    }
    video.written++;
}

#endif
