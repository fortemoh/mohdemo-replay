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

// The indexes kept, and what the app gets for a query

#include "../demo_cache.h"
#include "../demo_query.h"
#include "demo_test.h"
#include "demo_writer.h"

#include <chrono>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <stdexcept>
#include <type_traits>

#ifdef _WIN32
#    ifndef WIN32_LEAN_AND_MEAN
#        define WIN32_LEAN_AND_MEAN
#    endif
#    ifndef NOMINMAX
#        define NOMINMAX
#    endif
#    include <windows.h>
#else
#    include <sys/wait.h>
#    include <unistd.h>
#endif

enum { NOBODY, PSTN, BOB, QUOTED };

// pstn records, and kills Bob twice and the other once
static DemoIndex Demo()
{
    DemoIndex index;
    DemoKill  kill;

    index.duration   = 600000;
    index.names      = {"", "^1pstN", "Bob", "\"\xe9\\"};
    index.recorder   = {0, PSTN};
    index.serverInfo = "\\sv_fps\\20\\sv_hostname\\My server\\mapname\\obj/obj_team2";
    index.levels     = {
        {0, "obj/obj_team2", 0, 1000}
    };
    index.watches = {
        {0, {0, PSTN}, false}
    };
    index.rounds = {
        {0, 90000},
        {95000}
    };
    for (const int time : {10000, 11000, 100000}) {
        kill.time       = time;
        kill.fightStart = time - 200;
        kill.fightEnd   = time + 100;
        kill.killer     = {0, PSTN};
        kill.victim     = {time == 100000 ? 2 : 1, time == 100000 ? QUOTED : BOB};
        kill.weapon     = DemoWeapon::Sniper;
        kill.scope      = 300;
        kill.speed      = 250;
        index.kills.push_back(kill);
    }
    return index;
}

static void TestPacking()
{
    DemoIndex index = Demo();

    index.duration        = INT32_MAX;
    index.kills[2].time   = INT32_MAX;
    index.kills[1].killer = {-1, NOBODY};
    index.kills[1].idle   = 123456;
    index.kills[1].level  = 63;

    const std::string packed = Demo_PackIndex(index);
    const DemoIndex   back   = Demo_UnpackIndex(packed);
    CHECK(Demo_PackIndex(back) == packed);
    CHECK_EQUAL(back.duration, INT32_MAX);
    CHECK(back.names == index.names);
    CHECK_EQUAL(back.levels[0].map, "obj/obj_team2");
    CHECK_EQUAL(back.levels[0].defaultTicks, 1000);
    CHECK_EQUAL(back.rounds[0].end, 90000);
    CHECK_EQUAL(back.rounds[1].end, -1);
    CHECK_EQUAL(back.kills[1].time, 11000);
    CHECK_EQUAL(back.kills[1].fightStart, 10800);
    CHECK_EQUAL(back.kills[1].killer.client, -1);
    CHECK_EQUAL(back.kills[1].idle, 123456);
    CHECK_EQUAL(back.kills[1].seen, -1);
    CHECK_EQUAL(back.kills[1].level, 63);
    CHECK_EQUAL(back.kills[2].time, INT32_MAX);
    CHECK(back.kills[2].weapon == DemoWeapon::Sniper);
    CHECK_EQUAL(Demo_PackIndex(Demo_UnpackIndex(Demo_PackIndex({}))), Demo_PackIndex({}));
}

static void TestCache(const std::filesystem::path& file)
{
    const std::string packed = Demo_PackIndex(Demo());

    {
        DemoCache cache(file);
        DemoCache other(file); // of another tool

        CHECK(!cache.Find("a.dm3", {1, 2}));
        cache.Add("a.dm3", {1, 2}, "old");
        cache.Add("a.dm3", {1, 3}, packed);
        other.Add("b.dm3", {5, 6}, "b");
        cache.Add("c.dm3", {7, 8}, "c");
        CHECK(!cache.Find("a.dm3", {1, 2}));
        CHECK_EQUAL(*cache.Find("a.dm3", {1, 3}), packed);
    }

    // stopped as it wrote the last one
    std::filesystem::resize_file(file, std::filesystem::file_size(file) - 1);
    {
        DemoCache cache(file);

        CHECK_EQUAL(*cache.Find("a.dm3", {1, 3}), packed);
        CHECK(cache.Find("b.dm3", {5, 6}));
        CHECK(!cache.Find("c.dm3", {7, 8}));
        cache.Add("c.dm3", {7, 8}, "c");
    }
    CHECK_EQUAL(*DemoCache(file).Find("c.dm3", {7, 8}), "c");

    // of another version
    {
        std::ofstream out(file, std::ios::binary);
        out << "mohdemo index 0\nsomething else";
    }
    CHECK(!DemoCache(file).Find("a.dm3", {1, 3}));
    DemoCache(file).Add("a.dm3", {1, 3}, packed);
    CHECK_EQUAL(*DemoCache(file).Find("a.dm3", {1, 3}), packed);

    try {
        DemoCache cache(file / "in a file");
        CHECK(!"a cache that can't be written throws");
    } catch (const std::system_error&) {}
}

static std::string Answer(const std::vector<std::string>& fields)
{
    const std::string            packed = Demo_PackIndex(Demo());
    const std::vector<DemoEntry> demos  = {
        {"clan/some game.dm3", 1234, &packed},
        {"not indexed.dm3",    1235, nullptr}
    };
    JsonObject answer;

    Demo_AnswerQuery(answer, demos, Demo_ParseQuery(fields));
    return answer.End();
}

static bool IsListed(const std::vector<std::string>& fields)
{
    return Answer(fields).find("\"demos\":[]") == std::string::npos;
}

static void TestQueries()
{
    CHECK_EQUAL(
        Answer({}),
        "{\"demos\":[{\"path\":\"clan/some game.dm3\",\"date\":1234,\"duration\":600000,\"recorder\":\"^1pstN\","
        "\"levels\":[\"obj/obj_team2\"],\"rules\":\"default\",\"server\":\"My server\",\"frags\":3,\"length\":9600,"
        "\"players\":[]}],\"fraggers\":[[\"^1pstN\",3]],\"victims\":[[\"Bob\",2],[\"\\\"\xc3\xa9\\\\\",1]],"
        "\"recorders\":[[\"^1pstN\",1]]}"
    );

    // the players found, and still the others to choose
    const std::string bobs = Answer({"victim=b*b"});
    CHECK(bobs.find("\"frags\":2,\"length\":5300,\"players\":[[\"^1pstN\",2]]") != bobs.npos);
    CHECK(bobs.find("\"victims\":[[\"Bob\",2],[") != bobs.npos);
    const std::string found = Answer({"search=bob team2"});
    CHECK(found.find("\"frags\":3,\"length\":9600,\"players\":[[\"Bob\",0]]") != found.npos);

    CHECK(IsListed({"search=nothing", "search=CLAN game"}));
    CHECK(!IsListed({"search=clan nothing"}));
    CHECK(!IsListed({"search=dm3"}));
    {
        const std::string packed = Demo_PackIndex(Demo());
        JsonObject        dm8;

        Demo_AnswerQuery(dm8, {{"game.dm_8", 0, &packed}}, Demo_ParseQuery({"search=dm_8"}));
        CHECK_EQUAL(dm8.End().find("{\"demos\":[],"), 0u);
    }
    CHECK(IsListed({"recorder=x", "recorder=PST*"}));
    CHECK(!IsListed({"recorder=bob"}));
    CHECK(IsListed({"rules=default"}));
    CHECK(!IsListed({"rules=realism"}));
    CHECK(IsListed({"weapon=sniper", "from=recorder", "great=1", "level=obj/"}));
    CHECK(!IsListed({"weapon=smg"}));
    CHECK(!IsListed({"from=followed"}));
    CHECK(!IsListed({"killer=bob"}));

    for (const char *wrong : {"weapon=spoon", "from=nowhere", "color=red", "nothing"}) {
        try {
            Demo_ParseQuery({wrong});
            CHECK(!"a filter that isn't known throws");
        } catch (const std::invalid_argument&) {}
    }
}

static void TestShortDemos()
{
    DemoIndex  index = Demo();
    JsonObject listed, left, empty;

    index.duration           = 299999;
    const std::string packed = Demo_PackIndex(index);
    index.kills.clear();
    const std::string noFrags = Demo_PackIndex(index);

    Demo_AnswerQuery(left, {{"a.dm3", 0, &packed}}, Demo_ParseQuery({}));
    CHECK_EQUAL(left.End().find("{\"demos\":[],"), 0u);
    Demo_AnswerQuery(listed, {{"a.dm3", 0, &packed}}, Demo_ParseQuery({"short=1"}));
    CHECK_EQUAL(listed.End().find("{\"demos\":[{\"path\":\"a.dm3\""), 0u);
    Demo_AnswerQuery(empty, {{"a.dm3", 0, &noFrags}}, Demo_ParseQuery({"short=1"}));
    CHECK_EQUAL(empty.End().find("{\"demos\":[],"), 0u);
}

// each demo keeps its own server's name, however many are looked at together
static void TestServers()
{
    std::vector<std::string> packed;
    std::vector<DemoEntry>   demos;
    JsonObject               answer;

    for (int i = 0; i < 4000; i++) {
        DemoIndex index = Demo();

        index.serverInfo = "\\sv_hostname\\Server " + std::to_string(i);
        packed.push_back(Demo_PackIndex(index));
    }
    for (const std::string& one : packed) {
        demos.push_back({"game.dm3", 0, &one});
    }
    Demo_AnswerQuery(answer, demos, {});

    const std::string text = answer.End();
    for (size_t at = 0, i = 0; i < packed.size(); i++) {
        at = text.find("\"server\":\"Server " + std::to_string(i) + "\"", at);
        if (at == text.npos) {
            CHECK(!"a demo has its server's name");
            break;
        }
    }
}

// what the game is told of a demo comes back the same, or not at all when a part is missing
static void TestEvents()
{
    DemoIndex index = Demo();
    DemoShot  shot;
    int       next = 0;

    Demo_ShotNumbers(shot, [&](auto& number) { number = static_cast<std::decay_t<decltype(number)>>(++next / 7.0); });
    index.shots.assign(2, shot);
    index.shots[1].aims[2][1] = NAN; // of a broken demo

    const std::string text = Demo_Events(index);
    for (size_t size = 0; size <= text.size(); size++) {
        std::istringstream in(text.substr(0, size));
        DemoEvents         events;

        CHECK_EQUAL(Demo_ReadEvents(in, events), size == text.size());
        if (size == text.size()) {
            CHECK_EQUAL(events.duration, 600000);
            CHECK(events.rounds == std::vector<int>({0, 95000}));
            CHECK_EQUAL(events.deaths.size(), 3u);
            CHECK_EQUAL(events.deaths[2].time, 100000);
            CHECK_EQUAL(events.deaths[2].client, 2);
            CHECK_EQUAL(events.shots.size(), 1u);
            CHECK_EQUAL(events.shots[0].time, shot.time);
            CHECK_EQUAL(events.shots[0].speed, shot.speed);
            CHECK_EQUAL(events.shots[0].aims[2][1], shot.aims[2][1]);
        }
    }
}

static void TestClips()
{
    JsonObject answer;

    Demo_AnswerClips(answer, Demo(), Demo_ParseQuery({"victim=bob"}).filter);
    CHECK_EQUAL(
        answer.End(),
        "{\"clips\":[{\"start\":7800,\"end\":13100,\"view\":\"recorded\",\"client\":-1,\"frags\":["
        "{\"time\":10000,\"killer\":\"^1pstN\",\"victim\":\"Bob\",\"weapon\":\"sniper\"},"
        "{\"time\":11000,\"killer\":\"^1pstN\",\"victim\":\"Bob\",\"weapon\":\"sniper\"}]}]}"
    );
}

static void TestTool(const std::filesystem::path& folder, const char *tool)
{
    const std::filesystem::path demos = folder / "demos";
    DemoWriter                  writer;

    writer.configstrings[CS_SERVERINFO] = "\\mapname\\obj/obj_team2\\g_gametype\\3";
    writer.SetPlayer(0, "Rec");
    writer.SetPlayer(1, "Foe");
    writer.WriteGamestate(0);
    writer.WriteSnapshots(10);
    writer.Kill("Foe was sniped by Rec in the head");
    writer.WriteSnapshots(1);

    std::filesystem::create_directories(demos / ".hidden");
    for (const char *name : {"a.dm3", "b.dm_8", "c.DM_8", "note.txt", ".hidden/skip.dm_8"}) {
        std::ofstream(demos / name, std::ios::binary) << writer.data;
    }
    std::error_code noLinks; // Windows doesn't let everyone make one
    std::filesystem::create_symlink("loop.dm3", demos / "loop.dm3", noLinks);

#ifdef _WIN32
    SECURITY_ATTRIBUTES sa = {sizeof(sa), NULL, TRUE};
    HANDLE              inRead = NULL, inWrite = NULL, outRead = NULL, outWrite = NULL;
    CHECK(CreatePipe(&inRead, &inWrite, &sa, 0) && CreatePipe(&outRead, &outWrite, &sa, 0));
    SetHandleInformation(inWrite, HANDLE_FLAG_INHERIT, 0);
    SetHandleInformation(outRead, HANDLE_FLAG_INHERIT, 0);

    std::string cmd = std::string("\"") + tool + "\" serve \"" + (folder / "tool-indexes").string() + "\"";
    std::vector<char> mutableCmd(cmd.begin(), cmd.end());
    mutableCmd.push_back('\0');

    STARTUPINFOA        si = {};
    PROCESS_INFORMATION pi = {};
    si.cb         = sizeof(si);
    si.dwFlags    = STARTF_USESTDHANDLES;
    si.hStdInput  = inRead;
    si.hStdOutput = outWrite;
    si.hStdError  = GetStdHandle(STD_ERROR_HANDLE);
    CHECK(CreateProcessA(NULL, mutableCmd.data(), NULL, NULL, TRUE, 0, NULL, NULL, &si, &pi));
    CloseHandle(inRead);
    CloseHandle(outWrite);
    CloseHandle(pi.hThread);

    std::string pending;
    const auto  send = [&](const std::string& text) {
        DWORD written = 0;
        CHECK(WriteFile(inWrite, text.data(), static_cast<DWORD>(text.size()), &written, NULL)
              && written == text.size());
    };
    const auto readLine = [&]() -> std::string {
        while (true) {
            const size_t nl = pending.find('\n');
            if (nl != pending.npos) {
                std::string line = pending.substr(0, nl);
                if (!line.empty() && line.back() == '\r') {
                    line.pop_back();
                }
                pending.erase(0, nl + 1);
                return line;
            }
            char  chunk[1024];
            DWORD got = 0;
            if (!ReadFile(outRead, chunk, sizeof(chunk), &got, NULL) || !got) {
                return "";
            }
            pending.append(chunk, got);
        }
    };
#else
    int   in[2], out[2];
    pid_t process;

    CHECK(!pipe(in) && !pipe(out));
    process = fork();
    CHECK(process >= 0);
    if (!process) {
        dup2(in[0], STDIN_FILENO);
        dup2(out[1], STDOUT_FILENO);
        close(in[0]);
        close(in[1]);
        close(out[0]);
        close(out[1]);
        const std::string cache = (folder / "tool-indexes").string();
        execl(tool, tool, "serve", cache.c_str(), nullptr);
        _exit(127);
    }
    close(in[0]);
    close(out[1]);

    FILE *const to   = fdopen(in[1], "w");
    FILE *const from = fdopen(out[0], "r");
    CHECK(to && from);
    const auto readLine = [&]() -> std::string
    {
        std::string line;
        char        chunk[1024];

        while (fgets(chunk, sizeof(chunk), from)) {
            line += chunk;
            if (!line.empty() && line.back() == '\n') {
                line.pop_back();
                break;
            }
        }
        return line;
    };

    const auto send = [&](const std::string& text)
    {
        fputs(text.c_str(), to);
        fflush(to);
    };
#endif

    send("open\t1\t" + demos.string() + "\n");
    CHECK_EQUAL(readLine(), "{\"id\":\"1\",\"demos\":3}");

    std::string indexed;
    do {
        indexed = readLine();
    } while (!indexed.empty() && indexed.find("\"done\":3,\"total\":3") == indexed.npos);
    CHECK_EQUAL(indexed, "{\"event\":\"indexed\",\"done\":3,\"total\":3,\"failed\":[]}");

    send("query\t2\tshort=1\n");
    const std::string listed = readLine();
    CHECK(listed.find("\"path\":\"a.dm3\"") != listed.npos);
    CHECK(listed.find("\"path\":\"b.dm_8\"") != listed.npos);
    CHECK(listed.find("\"path\":\"c.DM_8\"") != listed.npos);
    CHECK(listed.find("note.txt") == listed.npos);
    CHECK(listed.find("skip.dm_8") == listed.npos);

#ifdef _WIN32
    CloseHandle(inWrite);
    CloseHandle(outRead);
    CHECK_EQUAL(WaitForSingleObject(pi.hProcess, 10000), static_cast<DWORD>(WAIT_OBJECT_0));
    DWORD exitCode = 1;
    CHECK(GetExitCodeProcess(pi.hProcess, &exitCode) && exitCode == 0);
    CloseHandle(pi.hProcess);
#else
    fclose(to);
    fclose(from);
    int status = 0;
    CHECK_EQUAL(waitpid(process, &status, 0), process);
    CHECK(WIFEXITED(status) && WEXITSTATUS(status) == 0);
#endif
}

int main(int argc, char **argv)
{
    const auto unique = std::chrono::steady_clock::now().time_since_epoch().count();
    const std::filesystem::path folder =
        std::filesystem::temp_directory_path() / ("test_demo_query-" + std::to_string(unique));

    std::filesystem::create_directories(folder);
    TestPacking();
    TestCache(folder / "indexes");
    TestQueries();
    TestShortDemos();
    TestServers();
    TestEvents();
    TestClips();
    if (argc > 1) {
        TestTool(folder, argv[1]);
    }
    std::filesystem::remove_all(folder);
    return failedChecks ? 1 : 0;
}
