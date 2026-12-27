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

#include <poll.h>
#include <signal.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

namespace fs = std::filesystem;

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
static DemoIndex ReadDemo(const std::string& path)
{
    const std::unique_ptr<FILE, int (*)(FILE *)> file(fopen(path.c_str(), "rb"), fclose);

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

static int PrintIndexes(char **paths, int count)
{
    int failed = 0;

    for (int i = 0; i < count; i++) {
        try {
            puts(IndexJson(paths[i], ReadDemo(paths[i])).c_str());
        } catch (const std::exception& error) {
            fprintf(stderr, "%s: %s\n", paths[i], error.what());
            failed++;
        }
    }

    return failed ? 1 : 0;
}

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
        struct Job {
            DemoFile    demo;
            pid_t       process;
            int         output;
            std::string result; // the index, or why there's none
        };

        bool ReadRequests();
        void Answer(const std::vector<std::string>& request);
        void Open(JsonObject& answer, const std::string& path);
        void Query(JsonObject& answer, const DemoQuery& query) const;
        void Clips(JsonObject& answer, const std::string& path, const DemoFilter& filter) const;

        void StartJobs();
        bool ReadJob(Job& job);
        void FinishJob(const Job& job);
        void StopJobs();
        void TellIndexed();

        DemoCache             cache;
        std::string           input; // of a request not whole yet
        fs::path              folder;
        std::vector<DemoFile> demos;   // the newest first
        std::vector<DemoFile> waiting; // the newest last
        std::vector<Job>      jobs;
        std::string           failed; // those that can't be indexed, in JSON
        size_t                done = 0;

        std::chrono::steady_clock::time_point told; // when it last told how many are
    };
} // namespace

static void Tell(const JsonObject& line)
{
    puts(line.End().c_str());
    fflush(stdout);
}

static std::optional<DemoStamp> FindStamp(const fs::path& path)
{
    struct stat info;

    if (stat(path.c_str(), &info) || !S_ISREG(info.st_mode)) {
        return std::nullopt;
    }

    return DemoStamp {info.st_size, info.st_mtim.tv_sec * int64_t(1000000000) + info.st_mtim.tv_nsec};
}

static bool IsDemo(const fs::path& path)
{
    const fs::path extension = path.extension();

    return !Q_stricmp(extension.c_str(), ".dm3") || !Q_stricmp(extension.c_str(), ".dm_8");
}

// the demos in a folder and those in it, but hidden ones, the newest first
static std::vector<DemoFile> FindDemos(const fs::path& folder)
{
    const auto            readable = fs::directory_options::skip_permission_denied;
    std::vector<DemoFile> demos;

    for (fs::recursive_directory_iterator it(folder, readable), end; it != end; ++it) {
        if (it->is_directory()) {
            if (it->path().filename().c_str()[0] == '.') {
                it.disable_recursion_pending();
            }
        } else if (IsDemo(it->path())) {
            if (const std::optional<DemoStamp> stamp = FindStamp(it->path())) {
                demos.push_back({it->path().lexically_relative(folder), *stamp});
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
    if (!fs::is_directory(path)) {
        throw std::runtime_error(path + " isn't a folder");
    }

    StopJobs();
    failed.clear();
    folder = fs::absolute(path).lexically_normal();
    demos  = FindDemos(folder);
    std::copy_if(
        demos.rbegin(),
        demos.rend(),
        std::back_inserter(waiting),
        [&](const DemoFile& demo) { return !cache.Find(folder / demo.path, demo.stamp); }
    );
    done = demos.size() - waiting.size();
    answer.Number("demos", static_cast<int64_t>(demos.size()));
}

void Server::Query(JsonObject& answer, const DemoQuery& query) const
{
    std::vector<DemoEntry> entries;

    for (const DemoFile& demo : demos) {
        entries.push_back({demo.path, demo.stamp.mtime / 1000000000, cache.Find(folder / demo.path, demo.stamp)});
    }
    Demo_AnswerQuery(answer, entries, query);
}

void Server::Clips(JsonObject& answer, const std::string& path, const DemoFilter& filter) const
{
    const std::optional<DemoStamp> stamp  = FindStamp(folder / path);
    const std::string *const       packed = stamp ? cache.Find(folder / path, *stamp) : nullptr;

    if (!packed) {
        throw std::runtime_error(path + " isn't indexed");
    }
    Demo_AnswerClips(answer, Demo_UnpackIndex(*packed), filter);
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
        std::istringstream       line(input.substr(0, end));
        std::vector<std::string> request(1);

        input.erase(0, end + 1);
        std::getline(line, request[0], '\t');
        for (std::string field; std::getline(line, field, '\t');) {
            request.push_back(field);
        }
        Answer(request);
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

void Server::TellIndexed()
{
    Tell(JsonObject()
             .Text("event", "indexed")
             .Number("done", static_cast<int64_t>(done))
             .Number("total", static_cast<int64_t>(demos.size()))
             .Json("failed", "[" + failed + "]"));
    told = std::chrono::steady_clock::now();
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

static fs::path DefaultCache()
{
    const char *const cache = getenv("XDG_CACHE_HOME");
    const char *const home  = getenv("HOME");

    return (cache && *cache ? fs::path(cache) : fs::path(home ? home : ".") / ".cache") / "mohdemo" / "indexes";
}

int main(int argc, char **argv)
{
    const std::string command = argc > 1 ? argv[1] : "";

    if (command == "index" && argc > 2) {
        return PrintIndexes(argv + 2, argc - 2);
    }
    if (command == "serve" && argc <= 3) {
        try {
            const fs::path cache = argc > 2 ? fs::path(argv[2]) : DefaultCache();

            fs::create_directories(fs::absolute(cache).parent_path());
            Server(cache).Run();
            return 0;
        } catch (const std::exception& error) {
            fprintf(stderr, "%s\n", error.what());
            return 1;
        }
    }

    fprintf(stderr, "Usage: mohdemo index <demo>...\n       mohdemo serve [cache file]\n");
    return 2;
}
