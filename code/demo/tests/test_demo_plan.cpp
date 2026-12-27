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

// Which kills are frags, which ones a filter keeps, and the clips that show them

#include "../demo_plan.h"
#include "demo_test.h"

#include <sstream>

enum { NOBODY, RECORDER, MATE, FOE, OTHER };

// a demo of 100 s, the recorder playing till 50 s and following their mate from then on
static DemoIndex Demo()
{
    DemoIndex index;

    index.duration = 100000;
    index.names    = {"", "^1Rec", "Ma  te", "Foe", "Other"};
    index.recorder = {0, RECORDER};
    index.levels   = {
        {0, "obj/obj_team2"}
    };
    index.rounds  = {{0}};
    index.watches = {
        {0,     {0, RECORDER}, false},
        {50000, {1, MATE},     true }
    };
    return index;
}

static void SetTime(DemoKill& kill, int time)
{
    kill.time = kill.fightStart = kill.fightEnd = time;
}

static DemoKill& AddKill(DemoIndex& index, int time, int killer, int victim)
{
    DemoKill kill;

    SetTime(kill, time);
    kill.killer = {killer - 1, killer};
    kill.victim = {victim - 1, victim};
    kill.weapon = DemoWeapon::Rifle;
    index.kills.push_back(kill);
    return index.kills.back();
}

static unsigned From(DemoSource source)
{
    return 1 << static_cast<int>(source);
}

// "start-end:frags" of each, "client@" before those filmed from
static std::string Clips(const DemoIndex& index, const DemoFilter& filter = {})
{
    std::ostringstream text;

    for (const DemoClip& clip : Demo_PlanClips(index, filter)) {
        text << (text.tellp() > 0 ? " " : "");
        if (clip.client >= 0) {
            text << clip.client << "@";
        }
        text << clip.start << "-" << clip.end << ":";
        for (size_t i = 0; i < clip.frags.size(); i++) {
            text << (i ? "," : "") << clip.frags[i];
        }
    }
    return text.str();
}

static std::string Frags(const DemoIndex& index, const DemoFilter& filter = {})
{
    std::ostringstream text;

    for (const int frag : Demo_Frags(index, filter)) {
        text << frag << " ";
    }
    return text.str();
}

static void TestNames()
{
    CHECK_EQUAL(Demo_CleanName("^1Rec^"), "rec^");
    CHECK_EQUAL(Demo_CleanName("  A ^2 b\xe9  C\x01 "), "a b c");
    CHECK_EQUAL(Demo_CleanName("\xd3\xd4"), "");

    CHECK(Demo_NameHas("mygrim", "grim"));
    CHECK(Demo_NameHas("gr1m", "gr*m"));
    CHECK(!Demo_NameHas("grm", "gr*m"));
    CHECK(!Demo_NameHas("grimm", "gr*mr"));
    CHECK(Demo_NameHas("a", "*"));
    CHECK(!Demo_NameHas("", "*"));
    CHECK(Demo_NameHas("", ""));
}

static void TestFrags()
{
    DemoIndex index = Demo();

    AddKill(index, 10000, RECORDER, FOE);
    AddKill(index, 20000, FOE, RECORDER);                          // the death of the player shown
    AddKill(index, 30000, RECORDER, MATE).teamKill = true;
    AddKill(index, 40000, RECORDER, FOE).weapon = DemoWeapon::Grenade;
    AddKill(index, 60000, FOE, RECORDER);                          // they follow their mate now
    AddKill(index, 70000, OTHER, MATE);
    AddKill(index, 80000, MATE, FOE);
    AddKill(index, 85000, MATE, OTHER).idle = 5001; // AFK victim
    AddKill(index, 86000, MATE, OTHER).idle = 5000;
    AddKill(index, 90000, NOBODY, FOE);
    CHECK_EQUAL(Frags(index), "0 4 6 8 ");
}

static void TestFilters()
{
    DemoIndex  index = Demo();
    DemoFilter filter;

    AddKill(index, 10000, RECORDER, FOE).weapon = DemoWeapon::Sniper;
    AddKill(index, 20000, FOE, MATE);
    AddKill(index, 60000, MATE, OTHER);
    DemoKill& filmed = AddKill(index, 70000, FOE, OTHER);
    filmed.seen      = 3000;
    filmed.idle      = 0;

    filter.killers = {"rec"};
    CHECK_EQUAL(Frags(index, filter), "0 ");
    filter.killers = {"m* te", "REC"};
    CHECK_EQUAL(Frags(index, filter), "0 2 ");
    filter.killers = {"foe"}; // never while they're shown
    CHECK_EQUAL(Frags(index, filter), "");
    filter.sources = From(DemoSource::Unshown);
    CHECK_EQUAL(Frags(index, filter), "3 ");
    filter.killers = {"^1", ""}; // nothing to look for
    CHECK_EQUAL(Frags(index, filter), "3 ");
    filter.sources = 0;
    CHECK_EQUAL(Frags(index, filter), "0 1 2 3 ");

    filter         = {};
    filter.victims = {"other"};
    CHECK_EQUAL(Frags(index, filter), "2 3 ");
    filter.weapons = 1 << static_cast<int>(DemoWeapon::Sniper);
    CHECK_EQUAL(Frags(index, filter), "");
    filter.victims.clear();
    CHECK_EQUAL(Frags(index, filter), "0 ");
    filter.levels = {"DM/"};
    CHECK_EQUAL(Frags(index, filter), "");
    filter.levels = {"dm/", "obj/"};
    CHECK_EQUAL(Frags(index, filter), "0 ");

    filter         = {};
    filter.sources = From(DemoSource::Recorder);
    CHECK_EQUAL(Frags(index, filter), "0 ");
    filter.sources = From(DemoSource::Followed);
    CHECK_EQUAL(Frags(index, filter), "2 ");
    filter.sources |= From(DemoSource::Unshown);
    CHECK_EQUAL(Frags(index, filter), "2 3 ");
    index.kills[3].seen = 2999;
    CHECK_EQUAL(Frags(index, filter), "2 ");
    index.kills[3].seen = 3000;
    index.kills[3].idle = -1; // their victim isn't there
    CHECK_EQUAL(Frags(index, filter), "2 ");
}

static void TestGreat()
{
    DemoIndex  index = Demo();
    DemoFilter filter;

    filter.great = true;
    DemoKill& slow = AddKill(index, 10000, RECORDER, FOE);
    slow.weapon    = DemoWeapon::Sniper;
    slow.scope     = 1001;
    slow.speed     = 30;
    CHECK_EQUAL(Frags(index, filter), "");
    index.kills[0].scope = 1000;
    CHECK_EQUAL(Frags(index, filter), "0 ");
    index.kills[0].scope = 1001;
    index.kills[0].speed = 31;
    CHECK_EQUAL(Frags(index, filter), "0 ");
    index.kills[0].speed = 0;

    // in a streak, whatever the other is made with, but for a grenade or of someone idle
    AddKill(index, 15000, RECORDER, OTHER);
    CHECK_EQUAL(Frags(index, filter), "0 1 ");
    index.kills[1].idle = 5001;
    CHECK_EQUAL(Frags(index, filter), "");
    index.kills[1].idle   = 5000;
    index.kills[1].weapon = DemoWeapon::Grenade;
    CHECK_EQUAL(Frags(index, filter), "");
    index.kills[1].weapon = DemoWeapon::Rifle;
    SetTime(index.kills[1], 15001);
    CHECK_EQUAL(Frags(index, filter), "1 ");
}

static void TestSpans()
{
    DemoIndex index = Demo();

    AddKill(index, 1000, RECORDER, FOE); // no earlier than the demo
    AddKill(index, 10000, RECORDER, FOE);
    AddKill(index, 15000, RECORDER, FOE); // 1 s apart plays on
    AddKill(index, 20001, RECORDER, FOE);
    AddKill(index, 99000, MATE, FOE);
    CHECK_EQUAL(Clips(index), "0-3000:0 8000-17000:1,2 18001-22001:3 97000-100000:4");
}

static void TestFights()
{
    DemoIndex index = Demo();
    DemoKill& kill  = AddKill(index, 20000, RECORDER, FOE);

    kill.fightStart = 18500;
    kill.fightEnd   = 21000;
    CHECK_EQUAL(Clips(index), "16500-23000:0");
    index.kills[0].fightStart = 2000;
    index.kills[0].fightEnd   = 40000;
    CHECK_EQUAL(Clips(index), "15000-25000:0");

    // not into the round before, nor the scores
    index.rounds = {
        {0,     17000, "Axis win!"  },
        {19000, 23500, "Allies win!"}
    };
    CHECK_EQUAL(Clips(index), "17000-23500:0");
    index.rounds[1].end = 20500;
    CHECK_EQUAL(Clips(index), "17000-22000:0");

    // one that goes back before the clip it joins
    index = Demo();
    AddKill(index, 20000, RECORDER, FOE);
    AddKill(index, 22000, RECORDER, FOE).fightStart = 18000;
    CHECK_EQUAL(Clips(index), "17000-24000:0,1");
    // and before the last two
    index = Demo();
    AddKill(index, 20000, RECORDER, FOE);
    AddKill(index, 25100, RECORDER, FOE);
    AddKill(index, 26000, RECORDER, FOE).fightStart = 10000;
    CHECK_EQUAL(Clips(index), "18000-28000:0,1,2");
}

static void TestLevels()
{
    DemoIndex index = Demo();

    index.levels.push_back({51000, "dm/mohdm6"});
    AddKill(index, 50000, RECORDER, FOE);
    AddKill(index, 52000, RECORDER, FOE).level = 1;
    CHECK_EQUAL(Clips(index), "48000-54000:0,1");
    SetTime(index.kills[1], 54001);
    CHECK_EQUAL(Clips(index), "48000-51000:0 52001-56001:1");
}

static void TestTeamKills()
{
    DemoIndex  index = Demo();
    DemoFilter filter;

    AddKill(index, 10000, RECORDER, FOE);
    AddKill(index, 12000, RECORDER, MATE).teamKill = true;
    AddKill(index, 14001, FOE, MATE).teamKill = true; // not theirs
    AddKill(index, 30000, RECORDER, MATE).teamKill = true;
    CHECK_EQUAL(Clips(index), "8000-14000:0");
    SetTime(index.kills[1], 12001);
    CHECK_EQUAL(Clips(index), "8000-12000:0");
    SetTime(index.kills[1], 11000);
    index.kills[1].weapon = DemoWeapon::Grenade;
    CHECK_EQUAL(Clips(index), "8000-12000:0");

    // only with a frag that's kept
    index.kills[1].weapon = DemoWeapon::Rifle;
    CHECK_EQUAL(Clips(index), "8000-13000:0");
    filter.victims = {"other"};
    CHECK_EQUAL(Clips(index, filter), "");
}

static void TestShown()
{
    DemoIndex  index = Demo();
    DemoFilter filter;

    // anyone's go over a change of the player shown, a player's don't
    AddKill(index, 49000, RECORDER, FOE);
    AddKill(index, 51000, MATE, FOE);
    CHECK_EQUAL(Clips(index), "47000-53000:0,1");
    filter.killers = {"rec"};
    CHECK_EQUAL(Clips(index, filter), "47000-50000:0");
    filter.killers = {"rec", "ma te"};
    CHECK_EQUAL(Clips(index, filter), "47000-53000:0,1"); // nothing in between

    index.watches.insert(index.watches.begin() + 1, {49500, {-1, NOBODY}, false});
    CHECK_EQUAL(Clips(index, filter), "47000-49500:0 50000-53000:1");
    CHECK_EQUAL(Clips(index), "47000-53000:0,1");
}

static void TestFilmed()
{
    DemoIndex  index = Demo();
    DemoFilter filter;

    filter.sources = From(DemoSource::Recorder) | From(DemoSource::Unshown);
    AddKill(index, 10000, RECORDER, FOE);
    AddKill(index, 13000, FOE, OTHER);
    AddKill(index, 14000, RECORDER, OTHER);
    index.kills[1].seen = 4000;
    index.kills[1].idle = 0;

    // each sees their own frag: halfway from one to the next
    CHECK_EQUAL(Clips(index, filter), "8000-11500:0 2@11500-13500:1 13500-16000:2");
    // the last two at the same time: only one can be shown
    SetTime(index.kills[2], 13000);
    CHECK_EQUAL(Clips(index, filter), "8000-11500:0 2@11500-13000:1 13000-15000:2");
    // no earlier than they're in the demo
    index.kills[1].fightStart = 9500;
    index.kills[1].seen       = 3000;
    filter.sources            = From(DemoSource::Unshown);
    CHECK_EQUAL(Clips(index, filter), "2@10000-15000:1");
    // a change of the player shown is nothing to them
    index.kills[2].killer = {2, FOE};
    index.kills[2].seen   = 4000;
    index.kills[2].idle   = 0;
    SetTime(index.kills[2], 17500);
    index.watches.insert(index.watches.begin() + 1, {15200, {1, MATE}, true});
    CHECK_EQUAL(Clips(index, filter), "2@10000-19500:1,2");
}

int main()
{
    TestNames();
    TestFrags();
    TestFilters();
    TestGreat();
    TestSpans();
    TestFights();
    TestLevels();
    TestTeamKills();
    TestShown();
    TestFilmed();
    return failedChecks ? 1 : 0;
}
