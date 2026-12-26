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

// demo_roster.h: who the players of a demo are, by client number and by name

#pragma once

#include "../qcommon/q_shared.h"

#include <array>
#include <map>
#include <string>
#include <string_view>

struct DemoFoundName {
    std::string name;        // empty for none
    int         client = -1; // -1 when not known
    size_t      at     = 0;  // where it is in the text
};

class DemoRoster
{
public:
    using Names = std::array<std::string, MAX_CLIENTS>;

    // the name in a client's info, empty when they leave
    void SetName(int client, const std::string& name);
    // everyone's, as a level starts
    void SetNames(const Names& names);
    // the name of a player whose info the demo doesn't have
    void Learn(const std::string& name);

    // the name a client has, empty when there's no such client
    const std::string& Name(int client) const;
    // who the player that has a name is: another name if they took this one from someone else
    const std::string& Identity(int client, const std::string& name) const;
    // the longest whole name at the start of text, or anywhere after it; players who left when no one there matches
    DemoFoundName Find(std::string_view text, bool atStart) const;

private:
    void UpdateIdentity(int client, const std::string& previous);

    Names                      names;
    Names                      identities;
    std::map<std::string, int> known; // every name seen, and the last client that had it
};
