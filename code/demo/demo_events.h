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

// demo_events.h: what the game is told of the demo it plays, for what it can't know as it plays: when rounds began,
// who is dead since, and the shots to come. The tool reads it ahead (mohdemo events), and the game a file of it
// (demoevents); without one it plays the demo as it comes. Times are msec from the demo's first snapshot.

#pragma once

#include "../qcommon/q_shared.h"
#include "../qcommon/bg_compat.h"
#include "../fgame/bg_public.h"

#include <istream>
#include <string>
#include <vector>

struct DemoShot {
    int    time      = 0;
    int    client    = -1;
    bool   scopedGun = false; // a rifle with a scope
    vec3_t start     = {};    // the shooter's eyes
    vec3_t end       = {};
    int    hitClient = -1; // the player it went through
    vec3_t hit       = {}; // where, from their origin
    vec3_t point     = {}; // and in the world, its end for none
    int    killed    = -1; // the player it killed
    // the shooter's pitch and yaw in the snapshot before, its own and the next;
    // time 0 for one they aren't in
    int    aimTimes[3] = {};
    float  aims[3][2]  = {};
    float  speed       = 0;
    int    scopeTime   = 0; // from when the shooter had a scope on, by how they moved and shot, 0 for none
};

struct DemoDeath {
    int time   = 0;
    int client = -1;
};

struct DemoEvents {
    int                    duration = 0; // 0 when they aren't known
    std::vector<int>       rounds;       // when each starts
    std::vector<DemoDeath> deaths;
    std::vector<DemoShot>  shots;
};

// the numbers of a shot, as they're written and read
template<typename Shot, typename Function>
void Demo_ShotNumbers(Shot& shot, Function number)
{
    number(shot.time);
    number(shot.client);
    number(shot.hitClient);
    number(shot.killed);
    number(shot.speed);
    number(shot.scopeTime);
    for (int i = 0; i < 3; i++) {
        number(shot.start[i]);
        number(shot.end[i]);
        number(shot.hit[i]);
        number(shot.point[i]);
        number(shot.aimTimes[i]);
        number(shot.aims[i][0]);
        number(shot.aims[i][1]);
    }
}

// A line for each, "round <time>", "death <time> <client>" and "shot <numbers>", then "end <duration>": false
// without it, when they aren't whole
inline bool Demo_ReadEvents(std::istream& in, DemoEvents& events)
{
    for (std::string what; in >> what;) {
        if (what == "round") {
            in >> events.rounds.emplace_back();
        } else if (what == "death") {
            DemoDeath& death = events.deaths.emplace_back();

            in >> death.time >> death.client;
        } else if (what == "shot") {
            Demo_ShotNumbers(events.shots.emplace_back(), [&](auto& number) { in >> number; });
        } else {
            return what == "end" && in >> events.duration && in.get() == '\n';
        }
    }
    return false;
}

// the player a snapshot shows, whom the recorder follows when it isn't them, or -1
inline int Demo_Shown(const playerState_t& ps, int recorder)
{
    const int  flags    = CPT_NormalizePlayerStateFlags(ps.net_pm_flags);
    const bool isCamera = flags & PMF_CAMERA_VIEW;
    const int  info     = ps.stats[STAT_INFOCLIENT];
    const int  followed = info >= 0 && info < MAX_CLIENTS ? info : -1;

    if (!(flags & PMF_SPECTATING)) {
        // a turret's camera is their own view, any other is the level's
        return isCamera && !(flags & PMF_TURRET) ? -1 : recorder;
    }

    // from behind them, or their own view, which Reloaded servers send under their number (SVF_VIEWCLIENT); stock ones
    // can leave an unspawned spectator's at 0
    return isCamera || (ps.clientNum != recorder && ps.clientNum == followed) ? followed : -1;
}
