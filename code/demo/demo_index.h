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

// demo_index.h: what happens in a demo, read in one pass without playing it
//
// Needs only the message code, so the game, the mohdemo tool and the tests share
// it. Reads Allied Assault demos. Times are msec from the demo's first snapshot
// and never go back. Text is as the demo has it (Latin-1, color codes in).

#pragma once

#include "../qcommon/q_shared.h"
#include "../qcommon/qcommon.h"

#include <functional>
#include <optional>
#include <string>
#include <vector>

enum class DemoWeapon {
    Other, // explosions, falls, being crushed..., and messages not known
    Pistol, Rifle, Sniper, Smg, Mg, Shotgun, Rocket, Grenade, Melee
};

struct DemoPlayer {
    int client = -1; // -1 when not known
    int name   = 0;  // in DemoIndex::names: who they are, a name taken from another player isn't theirs
};

struct DemoLevel {
    int         time = 0;
    std::string map;
    int         realismTicks = 0; // snapshots at a top speed only realism servers give
    int         defaultTicks = 0; // and only default ones
};

// who the demo shows from then on
struct DemoWatch {
    int        time = 0;
    DemoPlayer player;           // client -1 in free view
    bool       followed = false; // the recorder spectates them
};

struct DemoKill {
    int         time  = 0;
    int         level = 0; // in DemoIndex::levels
    DemoPlayer  killer;    // client -1 and no name for none
    DemoPlayer  victim;
    DemoWeapon  weapon = DemoWeapon::Other;
    std::string text; // the message
    bool        teamKill   = false;
    int         scope      = -1; // msec the killer had a scope on before the shot, -1 when not seen
    int         speed      = -1; // and their speed then
    int         idle       = -1; // msec the victim had given no input, -1 when not seen
    int         seen       = -1; // msec the killer had been in the snapshots without a break, -1 if not in the last
    int         fightStart = 0;  // the first and last shots of the fight it ends
    int         fightEnd   = 0;
};

// from the start of a level, or its restart
struct DemoRound {
    int         start = 0;
    int         end   = -1; // when the result was told, -1 if it wasn't
    std::string result;     // "Axis win!"
};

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

struct DemoIndex {
    int                      duration  = 0;
    bool                     truncated = false; // stopped at broken data
    std::vector<std::string> names     = {""};  // of the players, the first for none
    DemoPlayer               recorder;
    std::string              serverInfo; // of the first level
    std::vector<DemoLevel>   levels;
    std::vector<DemoWatch>   watches;
    std::vector<DemoKill>    kills;
    std::vector<DemoRound>   rounds;
    std::vector<DemoShot>    shots;
};

// reads up to len bytes into buffer, returns how many
using DemoRead = std::function<int(void *buffer, int len)>;

DemoIndex                 Demo_BuildIndex(const DemoRead& read);
int                       Demo_Shown(const playerState_t& ps, int recorder); // the player a snapshot shows, -1 for none
const char               *Demo_LevelRules(const DemoLevel& level); // "realism", "default", "mixed" or ""
const char               *Demo_WeaponName(DemoWeapon weapon);
std::optional<DemoWeapon> Demo_WeaponNamed(const std::string& name);
