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

// demo_plan.h: which kills are frags, which ones a filter keeps, and the clips
// that show them. The only place these rules are.

#pragma once

#include "demo_index.h"

#include <optional>

// whose a frag is, as the demo has it
enum class DemoSource {
    Recorder, // the recorder's, playing
    Followed, // that of a player they spectate
    Unshown   // someone else's, who is in the demo long enough to film
};

struct DemoFilter {
    // parts of names, any of them (Demo_NameHas)
    std::vector<std::string> killers;
    std::vector<std::string> victims;
    std::vector<std::string> levels;
    unsigned                 weapons = 0; // 1 << DemoWeapon, 0 for any
    // 1 << DemoSource; 0 for the players shown with killers, else for anyone, whoever is shown
    unsigned                 sources = 0;
    bool                     great   = false; // no slow scoped shots but in a streak
};

struct DemoClip {
    int              start  = 0;
    int              end    = 0;
    int              client = -1; // the fragger to film, -1 for whoever the demo shows
    std::vector<int> frags;       // in DemoIndex::kills
};

const char               *Demo_WeaponName(DemoWeapon weapon);
std::optional<DemoWeapon> Demo_WeaponNamed(const std::string& name);

const char *Demo_LevelRules(const DemoLevel& level); // "realism", "default", "mixed" or ""

// as names are compared: no color, case or extra spaces
std::string Demo_CleanName(const std::string& name);
// both clean; a * in part is any one character
bool Demo_NameHas(const std::string& name, const std::string& part);

// the frags the filter keeps, in DemoIndex::kills, in order
std::vector<int> Demo_Frags(const DemoIndex& index, const DemoFilter& filter);

// the clips that show them, in order, never overlapping
std::vector<DemoClip> Demo_PlanClips(const DemoIndex& index, const DemoFilter& filter);
