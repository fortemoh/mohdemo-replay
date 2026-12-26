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

// who the demo shows as a kill is made
enum class DemoSource {
    Recorder, // the killer, playing
    Followed, // the killer, spectated by the recorder
    Unshown   // someone else, the killer being in the demo long enough to film
};

struct DemoFilter {
    // parts of names, any of them; no color, case or extra spaces, * for any one character
    std::vector<std::string> killers;
    std::vector<std::string> victims;
    std::vector<std::string> levels;
    unsigned                 weapons = 0; // 1 << DemoWeapon, 0 for any
    unsigned                 sources = 0; // 1 << DemoSource, 0 for the demo as it is, whoever it shows
    bool                     great   = false; // no slow scoped shots but in a streak, no idle victims
};

struct DemoClip {
    int              start = 0;
    int              end   = 0;
    DemoSource       source = DemoSource::Recorder;
    int              client = -1; // the fragger to film when Unshown
    std::vector<int> kills;       // in DemoIndex::kills
};

bool Demo_NameHas(const std::string& name, const std::string& part);

// the kills the filter keeps, in order
std::vector<int> Demo_Frags(const DemoIndex& index, const DemoFilter& filter);

// the clips that show them, in order, never overlapping
std::vector<DemoClip> Demo_PlanClips(const DemoIndex& index, const DemoFilter& filter);
