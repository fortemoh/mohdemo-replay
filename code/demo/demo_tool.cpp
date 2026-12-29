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

// demo_tool.cpp: mohdemo, which tells what's in demos without the game
//
//   mohdemo index <demo>...     prints the index of each, a line of JSON
//   mohdemo serve [cache file]  answers the replay app (docs/replay-design.md)

#include "demo_cache.h"
#include "demo_index.h"
#include "demo_json.h"
#include "demo_query.h"

#include <algorithm>
#include <cerrno>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <iterator>
#include <memory>
#include <optional>
#include <sstream>
#include <stdexcept>
#include <string>
#include <system_error>
#include <thread>
#include <vector>

#ifdef _WIN32
#    ifndef WIN32_LEAN_AND_MEAN
#        define WIN32_LEAN_AND_MEAN
#    endif
#    ifndef NOMINMAX
#        define NOMINMAX
#    endif
#    include <condition_variable>
#    include <deque>
#    include <fcntl.h>
#    include <io.h>
#    include <mutex>
#    include <windows.h>
#    include <shellapi.h>
#else
#    include <poll.h>
#    include <signal.h>
#    include <sys/resource.h>
#    include <sys/stat.h>
#    include <sys/wait.h>
#    include <unistd.h>
#endif

namespace fs = std::filesystem;

#ifdef _WIN32
static std::wstring Utf8ToWide(const std::string& text)
{
    if (text.empty()) {
        return {};
    }
    const int len = MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), NULL, 0);
    if (len <= 0) {
        return {};
    }
    std::wstring wide(len, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), &wide[0], len);
    return wide;
}

static std::string WideToUtf8(const std::wstring& wide)
{
    if (wide.empty()) {
        return {};
    }
    const int len = WideCharToMultiByte(CP_UTF8, 0, wide.data(), static_cast<int>(wide.size()), NULL, 0, NULL, NULL);
    if (len <= 0) {
        return {};
    }
    std::string text(len, '\0');
    WideCharToMultiByte(CP_UTF8, 0, wide.data(), static_cast<int>(wide.size()), &text[0], len, NULL, NULL);
    return text;
}

static fs::path PathFromUtf8(const std::string& text)
{
    return fs::path(Utf8ToWide(text));
}

static std::string PathToUtf8(const fs::path& path)
{
    return WideToUtf8(path.wstring());
}

static std::string RelativeToUtf8(const fs::path& path)
{
    return WideToUtf8(path.generic_wstring());
}

static std::wstring QuoteWinArg(const std::wstring& arg)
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
#else
static fs::path PathFromUtf8(const std::string& text)
{
    return fs::path(text);
}

static std::string PathToUtf8(const fs::path& path)
{
    return path.string();
}

static std::string RelativeToUtf8(const fs::path& path)
{
    return path.string();
}
#endif

static std::string Player(const DemoIndex& index, const DemoPlayer& player)
{
    return JsonObject().Number("client", player.client).Text("name", index.names[player.name]).End();
}

static std::string IndexJson(const std::string& path, const DemoIndex& index)
{
    const auto levelJson = [](const DemoLevel& level)
    {
        return JsonObject()
            .Number("time", level.time)
            .Text("map", level.map)
            .Text("rules", Demo_LevelRules(level))
            .Number("realismTicks", level.realismTicks)
            .Number("defaultTicks", level.defaultTicks)
            .End();
    };
    const auto watchJson = [&](const DemoWatch& watch)
    {
        return JsonObject()
            .Number("time", watch.time)
            .Json("player", Player(index, watch.player))
            .Flag("followed", watch.followed)
            .End();
    };
    const auto killJson = [&](const DemoKill& kill)
    {
        return JsonObject()
            .Number("time", kill.time)
            .Number("level", kill.level)
            .Json("killer", Player(index, kill.killer))
            .Json("victim", Player(index, kill.victim))
            .Text("weapon", Demo_WeaponName(kill.weapon))
            .Text("text", kill.text)
            .Flag("teamKill", kill.teamKill)
            .Number("scope", kill.scope)
            .Number("speed", kill.speed)
            .Number("idle", kill.idle)
            .Number("seen", kill.seen)
            .Number("fightStart", kill.fightStart)
            .Number("fightEnd", kill.fightEnd)
            .End();
    };
    const auto roundJson = [](const DemoRound& round)
    { return JsonObject().Number("start", round.start).Number("end", round.end).Text("result", round.result).End(); };

    return JsonObject()
        .Path("path", path)
        .Number("duration", index.duration)
        .Flag("truncated", index.truncated)
        .Json("recorder", Player(index, index.recorder))
        .Text("serverInfo", index.serverInfo)
        .Json("levels", JsonList(index.levels, levelJson))
        .Json("watches", JsonList(index.watches, watchJson))
        .Json("kills", JsonList(index.kills, killJson))
        .Json("rounds", JsonList(index.rounds, roundJson))
        .Number("shots", index.shots.size())
        .End();
}

// one that isn't there or isn't a demo throws why
static DemoIndex ReadDemo(const fs::path& path)
{
#ifdef _WIN32
    const std::unique_ptr<FILE, int (*)(FILE *)> file(_wfopen(path.c_str(), L"rb"), fclose);
#else
    const std::unique_ptr<FILE, int (*)(FILE *)> file(fopen(path.c_str(), "rb"), fclose);
#endif

    if (!file) {
        throw std::system_error(errno, std::generic_category());
    }

    const DemoIndex index = Demo_BuildIndex(
        [&](void *buffer, int len) { return static_cast<int>(fread(buffer, 1, len, file.get())); }
    );
    if (ferror(file.get())) {
        throw std::system_error(errno, std::generic_category());
    }
    if (index.levels.empty()) {
        throw std::runtime_error("It isn't an Allied Assault demo");
    }

    return index;
}

static int PrintIndexes(const std::vector<std::string>& paths)
{
    int failed = 0;

    for (const std::string& path : paths) {
        try {
            puts(IndexJson(path, ReadDemo(PathFromUtf8(path))).c_str());
        } catch (const std::exception& error) {
            fprintf(stderr, "%s: %s\n", path.c_str(), error.what());
            failed++;
        }
    }

    return failed ? 1 : 0;
}

#ifdef _WIN32
// internal worker used by Server::StartJobs for process-isolated indexing on Windows
static int PackOneDemo(const std::string& path)
{
    std::string result;
    int         status = 0;

    try {
        result = Demo_PackIndex(ReadDemo(PathFromUtf8(path)));
    } catch (const std::exception& error) {
        result = error.what();
        status = 1;
    }

    if (!result.empty() && fwrite(result.data(), 1, result.size(), stdout) != result.size()) {
        return 1;
    }
    fflush(stdout);
    return status;
}
#endif

namespace
{
    struct DemoFile {
        std::string path; // in the folder opened
        DemoStamp   stamp;
    };

    // Answers a request at a time, and indexes in between: each demo in a process
    // of its own, so one that crashes it costs no other its index, and as the
    // message code isn't made for threads
    class Server
    {
    public:
        explicit Server(const std::string& cachePath)
            : cache(cachePath)
        {}

        // till the app closes its end
        void Run();

    private:
#ifdef _WIN32
        struct ActiveJob {
            std::mutex  handleMu;
            HANDLE      process = NULL;
            std::thread worker;
        };

        struct CompletedJob {
            uint64_t                   generation;
            DemoFile                   demo;
            std::string                result;
            DWORD                      exitCode;
            std::shared_ptr<ActiveJob> active;
        };

        void FinishJob(const DemoFile& demo, const std::string& result, DWORD exitCode);
#else
        struct Job {
            DemoFile    demo;
            pid_t       process;
            int         output;
            std::string result; // the index, or why there's none
        };

        bool ReadRequests();
        bool ReadJob(Job& job);
        void FinishJob(const Job& job);
#endif

        void AnswerLine(const std::string& lineText);
        void Answer(const std::vector<std::string>& request);
        void Open(JsonObject& answer, const std::string& path);
        void Query(JsonObject& answer, const DemoQuery& query) const;
        void Clips(JsonObject& answer, const std::string& path, const DemoFilter& filter) const;

        void StartJobs();
        void StopJobs();
        void TellIndexed();

        DemoCache             cache;
        fs::path              folder;
        std::vector<DemoFile> demos;   // the newest first
        std::vector<DemoFile> waiting; // the newest last
        std::string           failed;  // those that can't be indexed, in JSON
        size_t                done = 0;

        std::chrono::steady_clock::time_point told; // when it last told how many are

#ifdef _WIN32
        std::wstring                            selfExe;
        std::mutex                              mu;
        std::condition_variable                 cv;
        std::deque<std::string>                 requests;
        std::deque<CompletedJob>                completed;
        bool                                    eof        = false;
        uint64_t                                generation = 0;
        std::vector<std::shared_ptr<ActiveJob>> activeJobs;
#else
        std::string      input; // of a request not whole yet
        std::vector<Job> jobs;
#endif
    };
} // namespace

static void Tell(const JsonObject& line)
{
    puts(line.End().c_str());
    fflush(stdout);
}

static std::optional<DemoStamp> FindStamp(const fs::path& path)
{
#ifdef _WIN32
    WIN32_FILE_ATTRIBUTE_DATA info;

    if (!GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &info)
        || (info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) {
        return std::nullopt;
    }

    const int64_t  size       = (static_cast<int64_t>(info.nFileSizeHigh) << 32) | info.nFileSizeLow;
    const uint64_t ticks      = (static_cast<uint64_t>(info.ftLastWriteTime.dwHighDateTime) << 32)
                              | info.ftLastWriteTime.dwLowDateTime;
    constexpr uint64_t kEpoch = 116444736000000000ULL; // 1601-01-01 -> 1970-01-01 in 100ns units
    const int64_t  mtime      = ticks >= kEpoch ? static_cast<int64_t>((ticks - kEpoch) * 100ULL) : 0;

    return DemoStamp {size, mtime};
#else
    struct stat info;

    if (stat(path.c_str(), &info) || !S_ISREG(info.st_mode)) {
        return std::nullopt;
    }

    return DemoStamp {info.st_size, info.st_mtim.tv_sec * int64_t(1000000000) + info.st_mtim.tv_nsec};
#endif
}

static bool IsDemo(const fs::path& path)
{
    const std::string extension = PathToUtf8(path.extension());

    return !Q_stricmp(extension.c_str(), ".dm3") || !Q_stricmp(extension.c_str(), ".dm_8");
}

// the demos in a folder and those in it, but hidden ones, the newest first
static std::vector<DemoFile> FindDemos(const fs::path& folder)
{
    const auto            readable = fs::directory_options::skip_permission_denied;
    std::vector<DemoFile> demos;

    for (fs::recursive_directory_iterator it(folder, readable), end; it != end; ++it) {
        if (it->is_directory()) {
            const auto name = it->path().filename().native();
            if (!name.empty() && name[0] == '.') {
                it.disable_recursion_pending();
            }
        } else if (IsDemo(it->path())) {
            if (const std::optional<DemoStamp> stamp = FindStamp(it->path())) {
                demos.push_back({RelativeToUtf8(it->path().lexically_relative(folder)), *stamp});
            }
        }
    }
    std::sort(
        demos.begin(),
        demos.end(),
        [](const DemoFile& a, const DemoFile& b) { return a.stamp.mtime > b.stamp.mtime; }
    );

    return demos;
}

void Server::Open(JsonObject& answer, const std::string& path)
{
    const fs::path dir = PathFromUtf8(path);
    if (!fs::is_directory(dir)) {
        throw std::runtime_error(path + " isn't a folder");
    }

    StopJobs();
    failed.clear();
    folder = fs::absolute(dir).lexically_normal();
    demos  = FindDemos(folder);
    std::copy_if(
        demos.rbegin(),
        demos.rend(),
        std::back_inserter(waiting),
        [&](const DemoFile& demo) { return !cache.Find(PathToUtf8(folder / PathFromUtf8(demo.path)), demo.stamp); }
    );
    done = demos.size() - waiting.size();
    answer.Number("demos", static_cast<int64_t>(demos.size()));
}

void Server::Query(JsonObject& answer, const DemoQuery& query) const
{
    std::vector<DemoEntry> entries;

    for (const DemoFile& demo : demos) {
        entries.push_back(
            {demo.path, demo.stamp.mtime / 1000000000, cache.Find(PathToUtf8(folder / PathFromUtf8(demo.path)), demo.stamp)}
        );
    }
    Demo_AnswerQuery(answer, entries, query);
}

void Server::Clips(JsonObject& answer, const std::string& path, const DemoFilter& filter) const
{
    const fs::path                 full   = folder / PathFromUtf8(path);
    const std::optional<DemoStamp> stamp  = FindStamp(full);
    const std::string *const       packed = stamp ? cache.Find(PathToUtf8(full), *stamp) : nullptr;

    if (!packed) {
        throw std::runtime_error(path + " isn't indexed");
    }
    Demo_AnswerClips(answer, Demo_UnpackIndex(*packed), filter);
}

void Server::AnswerLine(const std::string& lineText)
{
    std::istringstream       line(lineText);
    std::vector<std::string> request(1);

    std::getline(line, request[0], '\t');
    for (std::string field; std::getline(line, field, '\t');) {
        request.push_back(field);
    }
    Answer(request);
}

void Server::Answer(const std::vector<std::string>& request)
{
    const std::string name = request[0];
    const std::string id   = request.size() > 1 ? request[1] : "";
    const auto        rest = request.begin() + std::min<size_t>(request.size(), name == "query" ? 2 : 3);
    const std::string path = request.size() > 2 ? request[2] : "";
    JsonObject        answer;

    if (name == "cancel") {
        StopJobs();
        return;
    }

    answer.Path("id", id);
    try {
        if (name == "open") {
            Open(answer, path);
        } else if (name == "query") {
            Query(answer, Demo_ParseQuery({rest, request.end()}));
        } else if (name == "clips") {
            Clips(answer, path, Demo_ParseQuery({rest, request.end()}).filter);
        } else {
            throw std::invalid_argument("There's no such request: " + name);
        }
    } catch (const std::exception& error) {
        answer = JsonObject().Path("id", id).Path("error", error.what());
    }
    Tell(answer);
    if (name == "open") {
        TellIndexed();
    }
}

void Server::TellIndexed()
{
    Tell(JsonObject()
             .Text("event", "indexed")
             .Number("done", static_cast<int64_t>(done))
             .Number("total", static_cast<int64_t>(demos.size()))
             .Json("failed", "[" + failed + "]"));
    told = std::chrono::steady_clock::now();
}

#ifdef _WIN32

void Server::StartJobs()
{
    static const size_t most = std::max(1u, std::thread::hardware_concurrency() / 2);

    while (!waiting.empty() && activeJobs.size() < most) {
        const DemoFile demo     = waiting.back();
        const fs::path fullPath = folder / PathFromUtf8(demo.path);

        SECURITY_ATTRIBUTES sa = {sizeof(sa), NULL, TRUE};
        HANDLE              readEnd = INVALID_HANDLE_VALUE, writeEnd = INVALID_HANDLE_VALUE;
        if (!CreatePipe(&readEnd, &writeEnd, &sa, 0)) {
            throw std::system_error(static_cast<int>(GetLastError()), std::system_category(), "Can't start indexing");
        }
        SetHandleInformation(readEnd, HANDLE_FLAG_INHERIT, 0);

        HANDLE nul = CreateFileW(
            L"NUL", GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, &sa, OPEN_EXISTING, 0, NULL
        );

        std::wstring cmd = QuoteWinArg(selfExe) + L" _pack " + QuoteWinArg(fullPath.wstring());
        std::vector<wchar_t> mutableCmd(cmd.begin(), cmd.end());
        mutableCmd.push_back(L'\0');

        STARTUPINFOW        si = {};
        PROCESS_INFORMATION pi = {};
        si.cb         = sizeof(si);
        si.dwFlags    = STARTF_USESTDHANDLES;
        si.hStdInput  = nul;
        si.hStdOutput = writeEnd;
        si.hStdError  = nul;

        const BOOL ok = CreateProcessW(
            selfExe.c_str(),
            mutableCmd.data(),
            NULL,
            NULL,
            TRUE,
            BELOW_NORMAL_PRIORITY_CLASS | CREATE_NO_WINDOW,
            NULL,
            NULL,
            &si,
            &pi
        );
        const DWORD err = ok ? 0 : GetLastError();
        CloseHandle(writeEnd);
        if (nul != INVALID_HANDLE_VALUE) {
            CloseHandle(nul);
        }
        if (!ok) {
            CloseHandle(readEnd);
            throw std::system_error(static_cast<int>(err), std::system_category(), "Can't start indexing");
        }
        CloseHandle(pi.hThread);

        auto           active = std::make_shared<ActiveJob>();
        const uint64_t gen    = generation;
        active->process       = pi.hProcess;
        active->worker        = std::thread([this, active, demo, gen, readEnd]() {
            std::string result;
            char        buffer[65536];
            DWORD       got = 0;
            while (ReadFile(readEnd, buffer, sizeof(buffer), &got, NULL) && got > 0) {
                result.append(buffer, got);
            }
            CloseHandle(readEnd);

            DWORD exitCode = 1;
            HANDLE proc = NULL;
            {
                std::lock_guard<std::mutex> lock(active->handleMu);
                proc = active->process;
            }
            if (proc) {
                WaitForSingleObject(proc, INFINITE);
                GetExitCodeProcess(proc, &exitCode);
                std::lock_guard<std::mutex> lock(active->handleMu);
                CloseHandle(active->process);
                active->process = NULL;
            }

            {
                std::lock_guard<std::mutex> lock(mu);
                completed.push_back({gen, demo, std::move(result), exitCode, active});
            }
            cv.notify_one();
        });

        activeJobs.push_back(active);
        waiting.pop_back();
    }
}

void Server::FinishJob(const DemoFile& demo, const std::string& result, DWORD exitCode)
{
    std::string error;

    if (exitCode == 0) {
        try {
            cache.Add(PathToUtf8(folder / PathFromUtf8(demo.path)), demo.stamp, result);
        } catch (const std::system_error& unwritten) {
            error = std::string("Its index can't be kept: ") + unwritten.what();
        }
    } else if (exitCode == 1 && !result.empty()) {
        error = result;
    } else {
        char codeBuf[64];
        snprintf(codeBuf, sizeof(codeBuf), "Reading it crashed (code 0x%08lX)", static_cast<unsigned long>(exitCode));
        error = codeBuf;
    }

    done++;
    if (!error.empty()) {
        failed += (failed.empty() ? "" : ",") + JsonObject().Path("path", demo.path).Path("error", error).End();
    }
    if (done == demos.size() || std::chrono::steady_clock::now() - told > std::chrono::milliseconds(250)) {
        TellIndexed();
    }
}

void Server::StopJobs()
{
    generation++;
    waiting.clear();
    for (const auto& active : activeJobs) {
        std::lock_guard<std::mutex> lock(active->handleMu);
        if (active->process) {
            TerminateProcess(active->process, 1);
        }
    }
    for (const auto& active : activeJobs) {
        if (active->worker.joinable()) {
            active->worker.join();
        }
    }
    activeJobs.clear();
    std::lock_guard<std::mutex> lock(mu);
    completed.clear();
}

void Server::Run()
{
    std::wstring exePath(32768, L'\0');
    const DWORD  exeLen = GetModuleFileNameW(NULL, &exePath[0], static_cast<DWORD>(exePath.size()));
    if (!exeLen || exeLen >= exePath.size()) {
        throw std::system_error(static_cast<int>(GetLastError()), std::system_category(), "Can't locate mohdemo");
    }
    exePath.resize(exeLen);
    selfExe = std::move(exePath);

    std::thread stdinThread([this]() {
        HANDLE      in = GetStdHandle(STD_INPUT_HANDLE);
        std::string pending;
        char        buffer[65536];
        DWORD       got = 0;

        while (ReadFile(in, buffer, sizeof(buffer), &got, NULL) && got > 0) {
            pending.append(buffer, got);
            std::vector<std::string> lines;
            for (size_t end = pending.find('\n'); end != pending.npos; end = pending.find('\n')) {
                std::string line = pending.substr(0, end);
                if (!line.empty() && line.back() == '\r') {
                    line.pop_back();
                }
                lines.push_back(std::move(line));
                pending.erase(0, end + 1);
            }
            if (!lines.empty()) {
                {
                    std::lock_guard<std::mutex> lock(mu);
                    for (std::string& line : lines) {
                        requests.push_back(std::move(line));
                    }
                }
                cv.notify_one();
            }
        }
        {
            std::lock_guard<std::mutex> lock(mu);
            eof = true;
        }
        cv.notify_one();
    });

    while (true) {
        StartJobs();

        std::deque<CompletedJob> doneBatch;
        std::deque<std::string>  reqBatch;
        bool                     isEof = false;
        {
            std::unique_lock<std::mutex> lock(mu);
            cv.wait(lock, [&]() { return !completed.empty() || !requests.empty() || eof; });
            doneBatch.swap(completed);
            reqBatch.swap(requests);
            isEof = eof;
        }

        for (CompletedJob& job : doneBatch) {
            if (job.active->worker.joinable()) {
                job.active->worker.join();
            }
            activeJobs.erase(std::remove(activeJobs.begin(), activeJobs.end(), job.active), activeJobs.end());
            if (job.generation == generation) {
                FinishJob(job.demo, job.result, job.exitCode);
            }
        }
        for (const std::string& line : reqBatch) {
            AnswerLine(line);
        }
        if (isEof && reqBatch.empty()) {
            break;
        }
    }

    StopJobs();
    if (stdinThread.joinable()) {
        stdinThread.join();
    }
}

#else

// false when the app is gone
bool Server::ReadRequests()
{
    char          buffer[65536];
    const ssize_t got = read(STDIN_FILENO, buffer, sizeof(buffer));

    if (got <= 0) {
        return false;
    }

    input.append(buffer, got);
    for (size_t end = input.find('\n'); end != input.npos; end = input.find('\n')) {
        std::string line = input.substr(0, end);
        if (!line.empty() && line.back() == '\r') {
            line.pop_back();
        }
        input.erase(0, end + 1);
        AnswerLine(line);
    }

    return true;
}

[[noreturn]] static void RunJob(const fs::path& demo, int output)
{
    std::string result;
    int         status = 0;

    setpriority(PRIO_PROCESS, 0, 10);
    try {
        result = Demo_PackIndex(ReadDemo(demo));
    } catch (const std::exception& error) {
        result = error.what();
        status = 1;
    }

    for (size_t at = 0; at < result.size();) {
        const ssize_t written = write(output, &result[at], result.size() - at);

        if (written < 0) {
            _exit(1);
        }
        at += written;
    }
    _exit(status);
}

void Server::StartJobs()
{
    static const size_t most = std::max(1u, std::thread::hardware_concurrency() / 2);

    while (!waiting.empty() && jobs.size() < most) {
        const DemoFile demo = waiting.back();
        int            ends[2];
        pid_t          process;

        if (pipe(ends) || (process = fork()) < 0) {
            throw std::system_error(errno, std::generic_category(), "Can't start indexing");
        }
        if (!process) {
            RunJob(folder / demo.path, ends[1]);
        }
        close(ends[1]);
        jobs.push_back({demo, process, ends[0], ""});
        waiting.pop_back();
    }
}

// false once it's over
bool Server::ReadJob(Job& job)
{
    char          buffer[65536];
    const ssize_t got = read(job.output, buffer, sizeof(buffer));

    if (got > 0) {
        job.result.append(buffer, got);
        return true;
    }

    FinishJob(job);
    return false;
}

void Server::FinishJob(const Job& job)
{
    std::string error;
    int         status;

    close(job.output);
    waitpid(job.process, &status, 0);
    if (WIFSIGNALED(status)) {
        error = std::string("Reading it crashed: ") + strsignal(WTERMSIG(status));
    } else if (WEXITSTATUS(status)) {
        error = job.result;
    } else {
        try {
            cache.Add(folder / job.demo.path, job.demo.stamp, job.result);
        } catch (const std::system_error& unwritten) {
            error = std::string("Its index can't be kept: ") + unwritten.what();
        }
    }

    done++;
    if (!error.empty()) {
        failed += (failed.empty() ? "" : ",") + JsonObject().Path("path", job.demo.path).Path("error", error).End();
    }
    if (done == demos.size() || std::chrono::steady_clock::now() - told > std::chrono::milliseconds(250)) {
        TellIndexed();
    }
}

void Server::StopJobs()
{
    for (const Job& job : jobs) {
        kill(job.process, SIGKILL);
        waitpid(job.process, nullptr, 0);
        close(job.output);
    }
    jobs.clear();
    waiting.clear();
}

void Server::Run()
{
    bool  isOpen = true;
    msg_t msg;

    // makes the tables the jobs read with, once for all
    MSG_Init(&msg, nullptr, 0);

    while (isOpen) {
        std::vector<pollfd> files = {
            {STDIN_FILENO, POLLIN, 0}
        };

        StartJobs();
        for (const Job& job : jobs) {
            files.push_back({job.output, POLLIN, 0});
        }
        if (poll(files.data(), files.size(), -1) < 0) {
            throw std::system_error(errno, std::generic_category(), "Can't wait for requests");
        }

        for (size_t i = jobs.size(); i > 0; i--) {
            if (files[i].revents && !ReadJob(jobs[i - 1])) {
                jobs.erase(jobs.begin() + i - 1);
            }
        }
        if (files[0].revents) {
            isOpen = ReadRequests();
        }
    }
    StopJobs();
}

#endif

static fs::path DefaultCache()
{
#ifdef _WIN32
    const wchar_t *const local = _wgetenv(L"LOCALAPPDATA");
    const wchar_t *const home  = _wgetenv(L"USERPROFILE");

    return (local && *local ? fs::path(local) : fs::path(home && *home ? home : L".")) / L"mohdemo" / L"indexes";
#else
    const char *const cache = getenv("XDG_CACHE_HOME");
    const char *const home  = getenv("HOME");

    return (cache && *cache ? fs::path(cache) : fs::path(home ? home : ".") / ".cache") / "mohdemo" / "indexes";
#endif
}

int main(int argc, char **argv)
{
    std::vector<std::string> args;
#ifdef _WIN32
    _setmode(_fileno(stdin), _O_BINARY);
    _setmode(_fileno(stdout), _O_BINARY);

    int      wargc = 0;
    LPWSTR  *wargv = CommandLineToArgvW(GetCommandLineW(), &wargc);
    if (wargv) {
        for (int i = 0; i < wargc; i++) {
            args.push_back(WideToUtf8(wargv[i]));
        }
        LocalFree(wargv);
    } else
#endif
    {
        for (int i = 0; i < argc; i++) {
            args.push_back(argv[i]);
        }
    }

    const std::string command = args.size() > 1 ? args[1] : "";

    if (command == "index" && args.size() > 2) {
        return PrintIndexes({args.begin() + 2, args.end()});
    }
#ifdef _WIN32
    if (command == "_pack" && args.size() == 3) {
        return PackOneDemo(args[2]);
    }
#endif
    if (command == "serve" && args.size() <= 3) {
        try {
            const fs::path cache = args.size() > 2 ? PathFromUtf8(args[2]) : DefaultCache();

            fs::create_directories(fs::absolute(cache).parent_path());
            Server(PathToUtf8(cache)).Run();
            return 0;
        } catch (const std::exception& error) {
            fprintf(stderr, "%s\n", error.what());
            return 1;
        }
    }

    fprintf(stderr, "Usage: mohdemo index <demo>...\n       mohdemo serve [cache file]\n");
    return 2;
}
