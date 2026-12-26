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

// demo_roster.cpp: who the players of a demo are, by client number and by name

#include "demo_roster.h"

#include <utility>

static bool IsWordEnd(std::string_view after)
{
    return after.empty() || after[0] == ' ' || after.substr(0, 2) == "'s";
}

// where name is in text as whole words: at its start, or anywhere after it
static size_t FindWhole(std::string_view text, std::string_view name, bool atStart)
{
    if (atStart) {
        return text.substr(0, name.size()) == name && IsWordEnd(text.substr(name.size())) ? 0 : text.npos;
    }

    for (size_t at = text.find(name, 1); at != text.npos; at = text.find(name, at + 1)) {
        if (text[at - 1] == ' ' && IsWordEnd(text.substr(at + name.size()))) {
            return at;
        }
    }

    return text.npos;
}

void DemoRoster::SetName(int client, const std::string& name)
{
    const std::string previous = std::exchange(names[client], name);

    UpdateIdentity(client, previous);
}

void DemoRoster::SetNames(const Names& newNames)
{
    const Names previous = std::exchange(names, newNames);

    for (int i = 0; i < MAX_CLIENTS; i++) {
        UpdateIdentity(i, previous[i]);
    }
}

void DemoRoster::Learn(const std::string& name)
{
    known.emplace(name, -1);
}

// One who renames is who their new name says, unless it's someone else's:
// teams take one player's name for fun
void DemoRoster::UpdateIdentity(int client, const std::string& previous)
{
    const std::string& name     = names[client];
    std::string&       identity = identities[client];

    if (name.empty()) {
        identity.clear();
        return;
    }

    known[name] = client;
    if (!identity.empty()) {
        if (name == previous) {
            return;
        }
        for (int i = 0; i < MAX_CLIENTS; i++) {
            if (i != client && (names[i] == name || identities[i] == name)) {
                return;
            }
        }
    }
    identity = name;
}

const std::string& DemoRoster::Name(int client) const
{
    static const std::string none;

    return client >= 0 && client < MAX_CLIENTS ? names[client] : none;
}

const std::string& DemoRoster::Identity(int client, const std::string& name) const
{
    return !name.empty() && Name(client) == name ? identities[client] : name;
}

DemoFoundName DemoRoster::Find(std::string_view text, bool atStart) const
{
    DemoFoundName found;
    const auto    consider = [&](const std::string& name, int client)
    {
        if (name.size() > found.name.size()) {
            const size_t at = FindWhole(text, name, atStart);

            if (at != text.npos) {
                found = {name, client, at};
            }
        }
    };

    for (int i = 0; i < MAX_CLIENTS; i++) {
        consider(names[i], i);
    }
    if (found.name.empty()) {
        // kills are told after a killer who left too
        for (const auto& [name, client] : known) {
            consider(name, client);
        }
    }

    return found;
}
