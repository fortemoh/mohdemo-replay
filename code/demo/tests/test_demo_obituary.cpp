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

// Names in messages, who players are, and what kills are made with

#include "../demo_obituary.h"
#include "../demo_plan.h"
#include "demo_test.h"

static DemoRoster Players()
{
    DemoRoster        roster;
    DemoRoster::Names names;

    names[0] = "Bob";
    names[1] = "Bob the Great";
    names[2] = "=[TAG]= Al 's";
    names[3] = "^1Red^7";
    names[4] = "a%b";
    roster.SetNames(names);
    return roster;
}

static void TestNames()
{
    const DemoRoster roster = Players();

    CHECK_EQUAL(roster.Find("Bob was shot", true).client, 0);
    CHECK_EQUAL(roster.Find("Bob the Great was shot", true).client, 1);
    CHECK_EQUAL(roster.Find("Bob the Greater was shot", true).client, 0);
    CHECK_EQUAL(roster.Find("Bobby was shot", true).client, -1);
    CHECK_EQUAL(roster.Find("=[TAG]= Al 's was shot", true).client, 2);
    CHECK_EQUAL(roster.Find("Bob", true).client, 0);
    CHECK_EQUAL(roster.Find("", true).client, -1);
    CHECK_EQUAL(roster.Find("was shot by Bob", true).client, -1);

    CHECK_EQUAL(roster.Find(" took Bob's rocket in the face", false).client, 0);
    CHECK_EQUAL(roster.Find(" took Bob's rocket in the face", false).at, 6u);
    CHECK_EQUAL(roster.Find(" was shot by Bob the Great in the head", false).client, 1);
    CHECK_EQUAL(roster.Find(" was shot by xBob", false).client, -1);
    CHECK_EQUAL(roster.Find("Bob was shot", false).client, -1); // not at the start
}

static void TestWhoLeft()
{
    DemoRoster roster = Players();

    roster.SetName(0, "");
    roster.SetName(1, "");
    CHECK_EQUAL(roster.Find("Bob was shot", true).client, 0);
    CHECK_EQUAL(roster.Find("Bob the Great was shot", true).client, 1);

    // whoever is there comes first
    roster.SetName(7, "Bob");
    CHECK_EQUAL(roster.Find("Bob was shot", true).client, 7);

    // only known from a message
    CHECK(roster.Find("Late was shot", true).name.empty());
    roster.Learn("Late");
    CHECK_EQUAL(roster.Find("Late was shot", true).name, "Late");
    CHECK_EQUAL(roster.Find("Late was shot", true).client, -1);
    roster.SetName(9, "Late");
    roster.SetName(9, "");
    roster.Learn("Late");
    CHECK_EQUAL(roster.Find("Late was shot", true).client, 9);
}

static void TestIdentities()
{
    DemoRoster roster = Players();

    // a new name is who they are
    roster.SetName(3, "Blue");
    CHECK_EQUAL(roster.Identity(3, "Blue"), "Blue");

    // but not someone else's, nor one they're known by
    roster.SetName(3, "Bob");
    CHECK_EQUAL(roster.Identity(3, "Bob"), "Blue");
    CHECK_EQUAL(roster.Identity(0, "Bob"), "Bob");
    roster.SetName(0, "Blue");
    CHECK_EQUAL(roster.Identity(0, "Blue"), "Bob");

    // till they leave
    roster.SetName(3, "");
    CHECK_EQUAL(roster.Identity(3, "Bob"), "Bob");
    roster.SetName(3, "Bob the Great");
    CHECK_EQUAL(roster.Identity(3, "Bob the Great"), "Bob the Great");

    // a name they no longer have, or no client
    CHECK_EQUAL(roster.Identity(3, "Old"), "Old");
    CHECK_EQUAL(roster.Identity(-1, "Old"), "Old");
    CHECK_EQUAL(roster.Identity(64, "Old"), "Old");
    CHECK_EQUAL(roster.Identity(20, ""), "");
}

static void CheckObituary(const std::string& text, int victim, int killer, DemoWeapon weapon)
{
    const DemoObituary obituary = Demo_ReadObituary(text, Players());

    if (obituary.victim.client != victim || obituary.killer.client != killer || obituary.weapon != weapon) {
        printf(
            "%s: %d killed %d with %s\n",
            text.c_str(),
            obituary.killer.client,
            obituary.victim.client,
            Demo_WeaponName(obituary.weapon)
        );
        failedChecks++;
    }
}

static void TestObituaries()
{
    CheckObituary("Bob was sniped by Bob the Great", 0, 1, DemoWeapon::Sniper);
    CheckObituary("Bob the Great was rifled by Bob in the left arm", 1, 0, DemoWeapon::Rifle);
    CheckObituary("Bob was perforated by ^1Red^7's SMG in the head", 0, 3, DemoWeapon::Smg);
    CheckObituary("=[TAG]= Al 's was machine-gunned by Bob in the neck", 2, 0, DemoWeapon::Mg);
    CheckObituary("Bob was gunned down by a%b", 0, 4, DemoWeapon::Pistol);
    CheckObituary("Bob was pumped full of buckshot by a%b", 0, 4, DemoWeapon::Shotgun);
    CheckObituary("Bob was hunted down by a%b", 0, 4, DemoWeapon::Shotgun);
    CheckObituary("Bob was clubbed by a%b", 0, 4, DemoWeapon::Melee);
    CheckObituary("Bob took a%b's rocket right in the kisser", 0, 4, DemoWeapon::Rocket);
    CheckObituary("Bob tripped on a%b's grenade", 0, 4, DemoWeapon::Grenade);
    CheckObituary("Bob is picking a%b's shrapnel out of his teeth", 0, 4, DemoWeapon::Grenade);
    CheckObituary("Bob was blown away by a%b", 0, 4, DemoWeapon::Other);

    CheckObituary("Bob tripped on his own grenade", 0, -1, DemoWeapon::Grenade);
    CheckObituary("Bob played catch with himself", 0, -1, DemoWeapon::Grenade);
    CheckObituary("Bob took himself out of commision", 0, -1, DemoWeapon::Other);
    CheckObituary("Bob cratered", 0, -1, DemoWeapon::Other);
    CheckObituary("Bob", 0, -1, DemoWeapon::Other);
    CheckObituary("", -1, -1, DemoWeapon::Other);

    // no one there has the name
    CheckObituary("Nobody was sniped by Someone", -1, -1, DemoWeapon::Sniper);
    CheckObituary("Bob was sniped by Someone", 0, -1, DemoWeapon::Sniper);

    CheckObituary("Bob a \xe9t\xe9 tu\xe9 par a%b dans la t\xeate", 0, 4, DemoWeapon::Sniper);
    CheckObituary("Bob a \xe9t\xe9 tu\xe9 par a%b avec un \xe9" "clat de grenade", 0, 4, DemoWeapon::Grenade);
    CheckObituary("Bob s\x92" "est fait tuer par a%b avec un pistolet mitrailleur", 0, 4, DemoWeapon::Smg);
    CheckObituary("Bob s\x92" "est fait descendre par a%b", 0, 4, DemoWeapon::Melee);
    CheckObituary("Bob s\x92" "est fait descendre par a%b dans le dos", 0, 4, DemoWeapon::Pistol);
    CheckObituary("Bob wurde niedergeschossen durch a%b", 0, 4, DemoWeapon::Rifle);
    CheckObituary("Bob trat auf a%b's Granate", 0, 4, DemoWeapon::Grenade);
    CheckObituary("Bob fue snipeado por a%b", 0, 4, DemoWeapon::Sniper);
}

static void TestWeaponNames()
{
    for (const char *name :
         {"other", "pistol", "rifle", "sniper", "smg", "mg", "shotgun", "rocket", "grenade", "melee"}) {
        const std::optional<DemoWeapon> weapon = Demo_WeaponNamed(name);

        CHECK(weapon.has_value());
        CHECK_EQUAL(std::string(Demo_WeaponName(*weapon)), name);
    }
    CHECK(!Demo_WeaponNamed("").has_value());
    CHECK(!Demo_WeaponNamed("bazooka").has_value());
}

int main()
{
    TestNames();
    TestWhoLeft();
    TestIdentities();
    TestObituaries();
    TestWeaponNames();
    return failedChecks ? 1 : 0;
}
