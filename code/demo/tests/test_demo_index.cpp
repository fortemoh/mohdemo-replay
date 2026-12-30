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

// What's read of a demo, then the same demo cut and broken everywhere: whatever
// is left of it, nothing is read or written out of place (run it with
// -fsanitize=address,undefined after a change). Real demos given are broken too:
//
//   test_demo_index [demo]...

#include "../demo_index.h"
#include "../demo_plan.h"
#include "demo_test.h"
#include "demo_writer.h"

#include <cstring>
#include <fstream>
#include <iterator>
#include <random>

static DemoIndex Index(const std::string& data)
{
    size_t at = 0;

    return Demo_BuildIndex(
        [&](void *buffer, int len)
        {
            const size_t got = std::min<size_t>(len, data.size() - at);

            memcpy(buffer, data.data() + at, got);
            at += got;
            return static_cast<int>(got);
        }
    );
}

static std::string Name(const DemoIndex& index, const DemoPlayer& player)
{
    return index.names[player.name] + "/" + std::to_string(player.client);
}

static std::string Killers(const DemoIndex& index)
{
    std::string text;

    for (const DemoKill& kill : index.kills) {
        text += Name(index, kill.killer) + ">" + Name(index, kill.victim) + (kill.teamKill ? "! " : " ");
    }
    return text;
}

enum { RECORDER, MATE, FOE, OTHER };

// the recorder and their mate against two others, 20 s in
static DemoWriter Match()
{
    DemoWriter demo;

    demo.configstrings[CS_SERVERINFO] = "\\mapname\\obj/obj_team2\\g_gametype\\3\\sv_hostname\\A server";
    demo.SetPlayer(RECORDER, "Rec");
    demo.SetPlayer(MATE, "Mate");
    demo.SetPlayer(FOE, "Foe");
    demo.SetPlayer(OTHER, "Other");
    demo.ps.fov               = 80;
    demo.ps.speed             = 250;
    demo.ps.stats[STAT_TEAM]  = TEAM_ALLIES;
    demo.ps.commandTime       = 1;
    demo.AddPlayer(RECORDER, 0, 0);
    demo.AddPlayer(MATE, EF_ALLIES, 100);
    demo.AddPlayer(FOE, EF_AXIS, 1000);
    demo.AddPlayer(OTHER, EF_AXIS, 2000);
    demo.WriteGamestate(RECORDER);
    demo.WriteSnapshots(400);
    return demo;
}

static void TestKills()
{
    DemoWriter demo = Match();

    // the recorder zooms in, for 1.5 s
    demo.ps.fov         = 20;
    demo.ps.velocity[0] = 30;
    demo.ps.velocity[1] = 40;
    demo.WriteSnapshots(30);
    demo.Kill("Foe was sniped by Rec in the head");
    demo.entities[MATE].netorigin[0] = 110; // moves
    demo.WriteSnapshots(1);

    demo.ps.fov = 80;
    demo.entities.erase(OTHER);
    demo.WriteSnapshots(20);
    demo.Kill("Mate was rifled by Rec");
    demo.Kill("Rec was bashed by Other");
    demo.Kill("Foe cratered");
    demo.WriteSnapshots(1);

    const DemoIndex index = Index(demo.data);
    CHECK(!index.truncated);
    CHECK_EQUAL(index.duration, demo.Time());
    CHECK_EQUAL(Name(index, index.recorder), "Rec/0");
    CHECK_EQUAL(index.levels.size(), 1u);
    CHECK_EQUAL(index.levels[0].map, "obj/obj_team2");
    CHECK_EQUAL(Killers(index), "Rec/0>Foe/2 Rec/0>Mate/1! Other/3>Rec/0 /-1>Foe/2 ");

    const DemoKill& snipe = index.kills[0];
    CHECK_EQUAL(snipe.time, 430 * DemoWriter::FRAME);
    CHECK(snipe.weapon == DemoWeapon::Sniper);
    CHECK_EQUAL(snipe.text, "Foe was sniped by Rec in the head");
    CHECK_EQUAL(snipe.scope, 31 * DemoWriter::FRAME);
    CHECK_EQUAL(snipe.speed, 50);
    CHECK_EQUAL(snipe.idle, 429 * DemoWriter::FRAME);
    CHECK_EQUAL(snipe.seen, 429 * DemoWriter::FRAME);
    CHECK_EQUAL(index.kills[1].scope, 0);
    CHECK_EQUAL(index.kills[1].idle, 20 * DemoWriter::FRAME); // since they moved
    CHECK_EQUAL(index.kills[2].scope, -1);                    // not the one shown
    CHECK_EQUAL(index.kills[2].seen, -1);                     // nor there

    // a pain flinch from taking a bullet doesn't clear an idle victim's timer
    demo = Match();
    demo.entities[MATE].netorigin[1] = 200; // out of the line of fire
    const vec3_t from = {0, 0, 50}, to = {1000, 0, 50};
    demo.Shoot(from, to);
    demo.WriteSnapshots(1);
    demo.entities[FOE].frameInfo[3].index = 376; // pain anim on the next snapshot
    demo.WriteSnapshots(4);
    demo.entities[FOE].frameInfo[3].index = 0;
    demo.WriteSnapshots(4);
    demo.Kill("Foe was perforated by Rec's SMG");
    demo.WriteSnapshots(1);
    CHECK_EQUAL(Index(demo.data).kills[0].idle, 408 * DemoWriter::FRAME);
}

static void TestNames()
{
    DemoWriter demo = Match();

    // a name taken from someone else isn't theirs, one of their own is
    demo.Rename(OTHER, "Foe");
    demo.Rename(FOE, "Enemy");
    demo.Kill("Mate was shot by Foe");
    demo.Kill("Mate was shot by Enemy");
    demo.WriteSnapshots(1);
    CHECK_EQUAL(Killers(Index(demo.data)), "Other/3>Mate/1 Enemy/2>Mate/1 ");

    // of two with that name, the one shown
    demo.Rename(FOE, "Rec");
    demo.Rename(RECORDER, "Foe");
    demo.Kill("Mate was shot by Foe");
    demo.WriteSnapshots(1);
    CHECK_EQUAL(Killers(Index(demo.data)), "Other/3>Mate/1 Enemy/2>Mate/1 Rec/0>Mate/1! ");

    // one who left, and one the demo starts without
    demo = Match();
    demo.Rename(FOE, "");
    demo.Print(HUD_MESSAGE_WHITE "Late has entered the battle");
    demo.Kill("Rec was shot by Foe");
    demo.Kill("Rec was shot by Late");
    demo.Kill("Rec was shot by Never");
    demo.WriteSnapshots(1);
    CHECK_EQUAL(Killers(Index(demo.data)), "Foe/2>Rec/0 Late/-1>Rec/0 /-1>Rec/0 ");
}

static void TestBigConfigstrings()
{
    DemoWriter        demo   = Match();
    const std::string number = std::to_string(CS_PLAYERS + FOE);

    demo.Command("bcs0 " + number + " \"\\na\"");
    demo.Command("bcs1 " + number + " \"me\\Lo\"");
    demo.Command("bcs2 " + number + " \"ng\"");
    demo.Kill("Rec was shot by Long");
    demo.WriteSnapshots(1);
    CHECK_EQUAL(Killers(Index(demo.data)), "Long/2>Rec/0 ");
}

static void TestLevelsAndRounds()
{
    DemoWriter demo = Match();

    demo.Print(HUD_MESSAGE_WHITE "Axis win!");
    demo.WriteSnapshots(100);
    demo.flags ^= SNAPFLAG_SERVERCOUNT;
    demo.WriteSnapshots(50);
    demo.configstrings[CS_SERVERINFO] = "\\mapname\\dm/mohdm6\\g_gametype\\1";
    demo.WriteGamestate(RECORDER);
    demo.Kill("Mate was shot by Rec"); // no team kills there
    demo.WriteSnapshots(50);

    const DemoIndex index = Index(demo.data);
    CHECK_EQUAL(index.levels.size(), 2u);
    CHECK_EQUAL(index.levels[1].time, 550 * DemoWriter::FRAME);
    CHECK_EQUAL(index.levels[1].map, "dm/mohdm6");
    CHECK_EQUAL(index.serverInfo.find("\\mapname\\obj/obj_team2"), 0u);
    CHECK_EQUAL(index.kills[0].level, 1);
    CHECK(!index.kills[0].teamKill);
    CHECK_EQUAL(index.rounds.size(), 3u);
    CHECK_EQUAL(index.rounds[0].end, 400 * DemoWriter::FRAME);
    CHECK_EQUAL(index.rounds[0].result, "Axis win!");
    CHECK_EQUAL(index.rounds[1].start, 500 * DemoWriter::FRAME);
    CHECK_EQUAL(index.rounds[1].end, -1);
    CHECK_EQUAL(index.rounds[2].start, 550 * DemoWriter::FRAME);
}

static void TestRules()
{
    DemoWriter demo = Match();

    CHECK_EQUAL(std::string(Demo_LevelRules(Index(demo.data).levels[0])), "");
    demo.ps.speed = 233;
    demo.WriteSnapshots(199);
    CHECK_EQUAL(std::string(Demo_LevelRules(Index(demo.data).levels[0])), "");
    demo.WriteSnapshots(1);
    CHECK_EQUAL(std::string(Demo_LevelRules(Index(demo.data).levels[0])), "realism");
    demo.ps.speed = 244;
    demo.WriteSnapshots(200);
    CHECK_EQUAL(std::string(Demo_LevelRules(Index(demo.data).levels[0])), "mixed");
}

static void TestWatches()
{
    DemoWriter demo = Match();

    demo.ps.net_pm_flags           = CPT_DenormalizePlayerStateFlags(PMF_SPECTATING | PMF_CAMERA_VIEW);
    demo.ps.stats[STAT_INFOCLIENT] = FOE;
    demo.WriteSnapshots(10);
    demo.ps.net_pm_flags = CPT_DenormalizePlayerStateFlags(PMF_SPECTATING);
    demo.WriteSnapshots(10);
    // Reloaded server-side first-person follow (SVF_VIEWCLIENT): spectating without camera view, ps.clientNum == followed
    demo.ps.clientNum              = MATE;
    demo.ps.stats[STAT_INFOCLIENT] = MATE;
    demo.WriteSnapshots(10);

    const DemoIndex index = Index(demo.data);
    CHECK_EQUAL(index.watches.size(), 4u);
    CHECK_EQUAL(Name(index, index.watches[0].player), "Rec/0");
    CHECK(!index.watches[0].followed);
    CHECK_EQUAL(Name(index, index.watches[1].player), "Foe/2");
    CHECK(index.watches[1].followed);
    CHECK_EQUAL(index.watches[1].time, 400 * DemoWriter::FRAME);
    CHECK_EQUAL(Name(index, index.watches[2].player), "/-1");
    CHECK(!index.watches[2].followed);
    CHECK_EQUAL(Name(index, index.watches[3].player), "Mate/1");
    CHECK(index.watches[3].followed);
}

// a turret's camera is the view of who is on it, any other isn't
static void TestCameras()
{
    DemoWriter demo = Match();

    demo.ps.net_pm_flags           = CPT_DenormalizePlayerStateFlags(PMF_CAMERA_VIEW | PMF_TURRET);
    demo.ps.stats[STAT_INFOCLIENT] = -1;
    demo.WriteSnapshots(10);
    CHECK_EQUAL(Index(demo.data).watches.size(), 1u);
    demo.ps.net_pm_flags           = CPT_DenormalizePlayerStateFlags(PMF_CAMERA_VIEW | PMF_INTERMISSION);
    demo.ps.stats[STAT_INFOCLIENT] = MATE; // whom they last looked at
    demo.WriteSnapshots(10);

    const DemoIndex index = Index(demo.data);
    CHECK_EQUAL(index.watches.size(), 2u);
    CHECK(!index.watches[0].followed);
    CHECK_EQUAL(Name(index, index.watches[1].player), "/-1");
}

static void TestShots()
{
    DemoWriter   demo  = Match();
    const vec3_t eyes  = {0, 0, 80};
    const vec3_t miss  = {900, 500, 80};
    const vec3_t wall  = {3000, 0, 50};
    const int    fired = 400 * DemoWriter::FRAME;

    // two misses, 2 s apart, then the one that kills
    demo.entities[MATE].netorigin[1] = 200;
    demo.ps.viewangles[YAW]          = 30;
    demo.Shoot(eyes, miss);
    demo.WriteSnapshots(40);
    demo.Shoot(eyes, miss);
    demo.WriteSnapshots(40);
    demo.ps.viewangles[YAW] = 0;
    demo.entities[FOE].eFlags |= EF_DEAD;
    demo.Kill("Foe was perforated by Rec's SMG");
    demo.Shoot(eyes, wall);
    demo.WriteSnapshots(100);

    const DemoIndex index = Index(demo.data);
    CHECK_EQUAL(index.shots.size(), 3u);
    CHECK_EQUAL(index.shots[0].client, static_cast<int>(RECORDER));
    CHECK_EQUAL(index.shots[0].time, fired);
    CHECK_EQUAL(index.shots[0].hitClient, -1);
    CHECK_EQUAL(index.shots[0].point[1], 500);
    CHECK_EQUAL(index.shots[0].killed, -1);

    const DemoShot& last = index.shots[2];
    CHECK_EQUAL(last.hitClient, static_cast<int>(FOE));
    CHECK_EQUAL(last.hit[2], 70);
    CHECK_EQUAL(last.killed, static_cast<int>(FOE));
    CHECK_EQUAL(last.aimTimes[0], fired + 79 * DemoWriter::FRAME);
    CHECK_EQUAL(last.aimTimes[1], fired + 80 * DemoWriter::FRAME);
    CHECK_EQUAL(last.aimTimes[2], fired + 81 * DemoWriter::FRAME);
    CHECK_EQUAL(last.aims[0][YAW], 30);
    CHECK_EQUAL(last.aims[1][YAW], 0);
    CHECK_EQUAL(index.kills[0].fightStart, fired);
    CHECK_EQUAL(index.kills[0].fightEnd, index.kills[0].time);
}

static void TestBackgroundScopeAndLadderAim()
{
    DemoWriter demo = Match();

    // Register a sniper and an SMG weapon model, attach sniper to background player MATE
    demo.configstrings[CS_MODELS + 10] = "models/weapons/springfield.tik";
    demo.configstrings[CS_MODELS + 11] = "models/weapons/thompsonsmg.tik";
    demo.WriteGamestate(RECORDER);

    entityState_t gun = {};
    MSG_GetNullEntityState(&gun);
    gun.number     = 100;
    gun.parent     = MATE;
    gun.modelindex = 10;
    demo.entities[100] = gun;
    demo.WriteSnapshots(20);

    // PVS drops MATE's weapon entity, then MATE fires a scoped shot at FOE
    demo.entities.erase(100);
    demo.WriteSnapshots(10);
    const vec3_t mateEyes = {100, 0, 80};
    const vec3_t foeBody  = {1000, 0, 80};
    demo.Shoot(mateEyes, foeBody);
    demo.WriteSnapshots(5);

    // Now MATE switches to SMG and fires again: should no longer count as scoped
    gun.modelindex     = 11;
    demo.entities[100] = gun;
    demo.WriteSnapshots(5);
    demo.Shoot(mateEyes, foeBody);
    demo.WriteSnapshots(5);

    // Ladder aim: MATE climbs a ladder with HEAD_TAG yaw/pitch turned
    demo.entities[MATE].eFlags |= EF_CLIMBWALL;
    demo.entities[MATE].netangles[YAW]       = 10;
    demo.entities[MATE].bone_angles[0][PITCH] = -15;
    demo.entities[MATE].bone_angles[0][YAW]   = 20;
    demo.WriteSnapshots(2);
    demo.Shoot(mateEyes, foeBody);
    demo.WriteSnapshots(5);

    // 4. On a turret (EF_PLAYER_ARTILLERY): head bone holds full (1x) pitch and yaw delta from body yaw
    demo.entities[MATE].eFlags                = EF_ALLIES | EF_PLAYER_ARTILLERY;
    demo.entities[MATE].netangles[YAW]        = 10;
    demo.entities[MATE].bone_angles[0][PITCH] = -15;
    demo.entities[MATE].bone_angles[0][YAW]   = 20;
    demo.WriteSnapshots(2);
    demo.Shoot(mateEyes, foeBody);
    demo.WriteSnapshots(5);

    const DemoIndex index = Index(demo.data);
    CHECK_EQUAL(index.shots.size(), 4u);
    CHECK(index.shots[0].scopedGun);
    CHECK(index.shots[0].scopeTime > 0);
    CHECK(!index.shots[1].scopedGun);
    CHECK_EQUAL(index.shots[1].scopeTime, 0);
    CHECK(std::fabs(index.shots[2].aims[1][PITCH] - (-30.0f)) < 1.0f);
    CHECK(std::fabs(index.shots[2].aims[1][YAW] - 50.0f) < 1.0f);
    CHECK(std::fabs(index.shots[3].aims[1][PITCH] - (-15.0f)) < 1.0f);
    CHECK(std::fabs(index.shots[3].aims[1][YAW] - 30.0f) < 1.0f);
}

// some of everything, to break
static std::string Mixture()
{
    DemoWriter   demo  = Match();
    const vec3_t eyes  = {0, 0, 80};
    const vec3_t wall  = {3000, 0, 50};

    for (int i = 0; i < 20; i++) {
        demo.Rename(OTHER, "Other" + std::to_string(i));
        demo.Kill("Foe was perforated by Rec's SMG");
        demo.Kill("Rec was shot by Foe");
        demo.Kill("Mate was shot by Rec");
        demo.Print(HUD_MESSAGE_WHITE "Allies win!");
        demo.Shoot(eyes, wall);
        demo.ps.fov = 20 + i;
        demo.flags ^= SNAPFLAG_SERVERCOUNT;
        demo.entities[MATE].netorigin[0] += 10;
        demo.WriteSnapshots(5);
    }
    demo.WriteGamestate(RECORDER);
    demo.WriteSnapshots(5);
    return demo.data;
}

// everything points to something, and goes forward
static void CheckSound(const DemoIndex& index)
{
    const auto isPlayer = [&](const DemoPlayer& player)
    {
        return player.client >= -1 && player.client < MAX_CLIENTS && player.name >= 0
            && player.name < static_cast<int>(index.names.size());
    };
    const auto check = [&](const auto& items, auto time, auto isSound)
    {
        int last = 0;

        for (const auto& item : items) {
            CHECK(item.*time >= last && item.*time <= index.duration && isSound(item));
            last = item.*time;
        }
    };

    check(index.levels, &DemoLevel::time, [](const DemoLevel&) { return true; });
    check(index.watches, &DemoWatch::time, [&](const DemoWatch& watch) { return isPlayer(watch.player); });
    check(
        index.rounds,
        &DemoRound::start,
        [](const DemoRound& round) { return round.end == -1 || round.end >= round.start; }
    );
    check(
        index.kills,
        &DemoKill::time,
        [&](const DemoKill& kill)
        {
            return isPlayer(kill.killer) && isPlayer(kill.victim) && kill.level >= 0
                && kill.level < static_cast<int>(index.levels.size()) && kill.fightStart <= kill.time
                && kill.fightEnd >= kill.time;
        }
    );
    check(
        index.shots, &DemoShot::time, [](const DemoShot& shot) { return shot.client >= 0 && shot.client < MAX_CLIENTS; }
    );

    for (const unsigned sources : {0u, 1u, 7u}) {
        DemoFilter filter;
        int        last = 0;

        filter.sources = sources;
        for (const DemoClip& clip : Demo_PlanClips(index, filter)) {
            CHECK(clip.start >= last && clip.end > clip.start && clip.end <= index.duration);
            last = clip.end;
        }
    }
}

static void TestBroken(const std::string& data, int times)
{
    std::mt19937 dice(1);

    CheckSound(Index(data));
    for (int i = 0; i < times; i++) {
        std::string broken = data;

        if (i % 3) {
            // a few bits, or a run of bytes
            for (int j = 0; j < 1 + i % 5; j++) {
                broken[dice() % broken.size()] ^= 1 << dice() % 8;
            }
            if (i % 3 == 2) {
                for (size_t at = dice() % broken.size(), end = std::min(broken.size(), at + 40); at < end; at++) {
                    broken[at] = static_cast<char>(dice());
                }
            }
        } else {
            broken.resize(dice() % broken.size());
        }
        CheckSound(Index(broken));
    }
}

// a length that isn't one
static void TestFrames()
{
    const std::string data = Match().data;

    CHECK(!Index("").truncated);
    CHECK_EQUAL(Index("").names.size(), 1u);
    CHECK(Index(std::string(8, '\x7f')).truncated);
    CHECK(Index("not a demo, but some text that goes on").truncated);
    CHECK(!Index(data + std::string(8, '\xff')).truncated);
    CHECK(Index(data.substr(0, data.size() - 1)).truncated);
    CHECK(!Index(data.substr(0, data.size() - 1)).levels.empty());
}

int main(int argc, char **argv)
{
    TestKills();
    TestNames();
    TestBigConfigstrings();
    TestLevelsAndRounds();
    TestRules();
    TestWatches();
    TestCameras();
    TestShots();
    TestBackgroundScopeAndLadderAim();
    TestFrames();
    TestBroken(Mixture(), 3000);

    for (int i = 1; i < argc; i++) {
        std::ifstream file(argv[i], std::ios::binary);

        TestBroken({std::istreambuf_iterator<char>(file), {}}, 30);
    }
    return failedChecks ? 1 : 0;
}
