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

// demo_obituary.cpp: who killed whom with what, from the message that tells it

#include "demo_obituary.h"

struct ObituaryWords {
    const char *words;
    DemoWeapon  weapon;
    bool        last = false; // only when nothing comes after them but the killer
};

// The words of Player::Obituary that tell the weapon, then those of the
// French, German, Spanish and Portuguese games' servers seen, each checked
// against the gun the killer held. The French tell rifle kills as sniper ones.
// Text is Latin-1, its escapes split where the next letter reads as a digit.
static const ObituaryWords obituaryWords[] = {
    {"was sniped by",                                 DemoWeapon::Sniper },
    {"was rifled by",                                 DemoWeapon::Rifle  },
    {"was perforated by",                             DemoWeapon::Smg    },
    {"was machine-gunned by",                         DemoWeapon::Mg     },
    {"was gunned down by",                            DemoWeapon::Pistol },
    {"was pumped full of buckshot by",                DemoWeapon::Shotgun},
    {"was hunted down by",                            DemoWeapon::Shotgun},
    {"was bashed by",                                 DemoWeapon::Melee  },
    {"was clubbed by",                                DemoWeapon::Melee  },
    {"played catch with himself",                     DemoWeapon::Grenade},
    {"took himself out of commision",                 DemoWeapon::Other  },
    {"took",                                          DemoWeapon::Rocket },
    {"rocketed himself",                              DemoWeapon::Rocket },
    {"caught a rocket",                               DemoWeapon::Rocket },

    {"a \xe9t\xe9 tu\xe9 par",                        DemoWeapon::Sniper },
    {"avec un pistolet mitrailleur",                  DemoWeapon::Smg    },
    {"a \xe9t\xe9 fusill\xe9 par",                    DemoWeapon::Mg     },
    // a pistol's butt has no place on the body
    {"s\x92" "est fait descendre par",                DemoWeapon::Melee,  true},
    {"s\x92" "est fait descendre par",                DemoWeapon::Pistol },
    {"a \xe9t\xe9 \xe9limin\xe9 par",                 DemoWeapon::Melee  },
    {"s\x92" "est fait abattre par",                  DemoWeapon::Shotgun},
    {"s\x92" "est fait liquider par",                 DemoWeapon::Shotgun},

    {"wurde getroffen durch",                         DemoWeapon::Sniper },
    {"wurde niedergeschossen durch",                  DemoWeapon::Rifle  },
    {"wurde perforiert durch",                        DemoWeapon::Smg    },
    {"wurde zersiebt durch",                          DemoWeapon::Mg     },
    {"wurde erschossen durch",                        DemoWeapon::Pistol },
    {"wurde mit Schrot vollgepumpt durch",            DemoWeapon::Shotgun},
    {"wurde zur Strecke gebracht durch",              DemoWeapon::Shotgun},
    {"wurde geschlagen durch",                        DemoWeapon::Melee  },
    {"wurde niedergekn\xfcppelt durch",               DemoWeapon::Melee  },
    {"w\xe4hlt",                                      DemoWeapon::Grenade},
    {"spielt mit sich selber Fangen",                 DemoWeapon::Grenade},
    {"nahm",                                          DemoWeapon::Rocket },

    {"fue snipeado por",                              DemoWeapon::Sniper },
    {"fue abatido con un rifle de francotirador por", DemoWeapon::Sniper },
    {"levou uma snipada do",                          DemoWeapon::Sniper },
};

static const char *const weaponNames[] = {
    "other", "pistol", "rifle", "sniper", "smg", "mg", "shotgun", "rocket", "grenade", "melee"};

const char *Demo_WeaponName(DemoWeapon weapon)
{
    return weaponNames[static_cast<int>(weapon)];
}

std::optional<DemoWeapon> Demo_WeaponNamed(const std::string& name)
{
    for (size_t i = 0; i < ARRAY_LEN(weaponNames); i++) {
        if (name == weaponNames[i]) {
            return static_cast<DemoWeapon>(i);
        }
    }

    return std::nullopt;
}

// words is the message without the names, between spaces
static DemoWeapon ObituaryWeapon(const std::string& words)
{
    for (const char *grenade : {"grenade", "shrapnel", "granate", "granada"}) {
        if (Q_stristr(words.c_str(), grenade)) {
            return DemoWeapon::Grenade;
        }
    }

    for (const ObituaryWords& known : obituaryWords) {
        const std::string whole = std::string(" ") + known.words + " ";
        const size_t      at    = words.find(whole);

        if (at != words.npos && (!known.last || words.find_first_not_of(' ', at + whole.size()) == words.npos)) {
            return known.weapon;
        }
    }

    return DemoWeapon::Other;
}

// Always "<victim> was ... by <killer> ...", or another wording that starts
// with the victim
DemoObituary Demo_ReadObituary(const std::string& text, const DemoRoster& roster)
{
    DemoObituary obituary;
    std::string  words = text;

    obituary.victim = roster.Find(text, true);
    if (!obituary.victim.name.empty()) {
        words.erase(0, obituary.victim.name.size());
        obituary.killer = roster.Find(words, false);
        words.erase(obituary.killer.at, obituary.killer.name.size());
    }
    obituary.weapon = ObituaryWeapon(" " + words + " ");

    return obituary;
}
