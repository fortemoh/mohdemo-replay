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

// demo_plan.cpp: which kills are frags, which ones a filter keeps, and the clips
// that show them

#include "demo_plan.h"

#include <algorithm>
#include <iterator>
#include <utility>

// All in msec. A clip shows this much before the fight a kill ends and after
// it, and the fight itself up to FIGHT_MOST from the kill.
static constexpr int BEFORE     = 2000;
static constexpr int AFTER      = 2000;
static constexpr int FIGHT_MOST = 5000;

// clips closer than this play as one
static constexpr int JOIN_GAP = 1000;

// a team kill plays with a frag of the same player this close: a teammate hit while shooting at an enemy
static constexpr int TEAM_KILL_NEAR = 2000;

// how long a fragger who isn't shown is in the demo before, to film them
static constexpr int UNSHOWN_SEEN = 3000;

// a victim who gave no input for longer than this is AFK, in msec
static constexpr int IDLE_VICTIM = 5000;

// What isn't great: a sniper frag made with the scope on for longer than
// GREAT_SCOPE at GREAT_SPEED or slower, without another of the same player in GREAT_STREAK
static constexpr int GREAT_SCOPE  = 1000;
static constexpr int GREAT_SPEED  = 30;
static constexpr int GREAT_STREAK = 5000;

static constexpr unsigned SHOWN =
    1 << static_cast<int>(DemoSource::Recorder) | 1 << static_cast<int>(DemoSource::Followed);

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

// 10 seconds that tell, 80 % of them one kind: none of those levels came out as
// the other kind
const char *Demo_LevelRules(const DemoLevel& level)
{
    const int total = level.realismTicks + level.defaultTicks;

    if (total < 200) {
        return "";
    }
    if (level.realismTicks * 5 >= total * 4) {
        return "realism";
    }

    return level.defaultTicks * 5 >= total * 4 ? "default" : "mixed";
}

std::string Demo_CleanName(const std::string& name)
{
    std::string clean;

    for (const char *c = name.c_str(); *c; c++) {
        if (Q_IsColorString(c)) {
            c++;
        } else if (*c > ' ' && *c <= '~') {
            clean += static_cast<char>(tolower(*c));
        } else if (*c == ' ' && !clean.empty() && clean.back() != ' ') {
            clean += ' ';
        }
    }
    if (!clean.empty() && clean.back() == ' ') {
        clean.pop_back();
    }

    return clean;
}

bool Demo_NameHas(const std::string& name, const std::string& part)
{
    const auto matches = [](char c, char wanted) { return wanted == '*' || wanted == c; };

    return part.empty() || std::search(name.begin(), name.end(), part.begin(), part.end(), matches) != name.end();
}

static std::vector<std::string> CleanNames(const std::vector<std::string>& names)
{
    std::vector<std::string> clean;

    std::transform(names.begin(), names.end(), std::back_inserter(clean), Demo_CleanName);
    return clean;
}

// a part with nothing to look for isn't one
static std::vector<std::string> CleanParts(const std::vector<std::string>& parts)
{
    std::vector<std::string> clean = CleanNames(parts);

    clean.erase(std::remove(clean.begin(), clean.end(), ""), clean.end());
    return clean;
}

// which of names have one of parts, both clean: all when there are none
static std::vector<bool> NamesWith(const std::vector<std::string>& names, const std::vector<std::string>& parts)
{
    std::vector<bool> with;

    for (const std::string& name : names) {
        const auto isIn = [&](const std::string& part) { return Demo_NameHas(name, part); };

        with.push_back(parts.empty() || std::any_of(parts.begin(), parts.end(), isIn));
    }

    return with;
}

namespace
{
    // a clip being put together
    struct Span {
        DemoClip         clip;
        int              firstKill; // when its kills were made
        int              lastKill;
        const DemoWatch *shown; // while no one else may be, null when anyone may
    };

    class DemoPlanner
    {
    public:
        DemoPlanner(const DemoIndex& index, const DemoFilter& filter);

        std::vector<int>      Frags() const;
        std::vector<DemoClip> Clips() const;

    private:
        bool IsSame(const DemoPlayer& a, const DemoPlayer& b) const;
        bool IsFrag(const DemoKill& kill) const;
        bool IsStreak(const DemoKill& kill) const;
        bool IsGreat(const DemoKill& kill) const;
        bool IsPlayed(const DemoKill& kill) const;
        bool IsKept(const DemoKill& kill) const;

        std::optional<DemoSource> Source(const DemoKill& kill) const;
        Span                      KillSpan(const DemoKill& kill) const;

        template<typename Function>
        bool AnyNear(const DemoKill& kill, int msec, Function function) const;

        const DemoIndex&  demo;
        const DemoFilter& wanted;
        unsigned          sources;

        // of DemoIndex::names, clean, and DemoIndex::levels
        std::vector<std::string> names;
        std::vector<bool>        isKiller;
        std::vector<bool>        isVictim;
        std::vector<bool>        isLevel;
    };
} // namespace

DemoPlanner::DemoPlanner(const DemoIndex& index, const DemoFilter& filter)
    : demo(index)
    , wanted(filter)
    , sources(filter.sources)
    , names(CleanNames(index.names))
{
    const std::vector<std::string> killers = CleanParts(filter.killers);
    std::vector<std::string>       maps;

    for (const DemoLevel& level : index.levels) {
        maps.push_back(Demo_CleanName(level.map));
    }
    isKiller = NamesWith(names, killers);
    isVictim = NamesWith(names, CleanParts(filter.victims));
    isLevel  = NamesWith(maps, CleanParts(filter.levels));

    if (!sources && !killers.empty()) {
        sources = SHOWN;
    }
}

// the last of a list that started at time or before, null when none did
template<typename Item>
static const Item *LastAt(const std::vector<Item>& items, int Item::*start, int time)
{
    const auto after = std::upper_bound(
        items.begin(), items.end(), time, [&](int at, const Item& item) { return at < item.*start; }
    );

    return after == items.begin() ? nullptr : &*std::prev(after);
}

// Whether a function is true for another kill at most msec before or after one
template<typename Function>
bool DemoPlanner::AnyNear(const DemoKill& kill, int msec, Function function) const
{
    const std::vector<DemoKill>& kills = demo.kills;
    const size_t                 at    = &kill - kills.data();

    for (size_t i = at; i > 0 && kill.time - kills[i - 1].time <= msec; i--) {
        if (function(kills[i - 1])) {
            return true;
        }
    }
    for (size_t i = at + 1; i < kills.size() && kills[i].time - kill.time <= msec; i++) {
        if (function(kills[i])) {
            return true;
        }
    }

    return false;
}

// one who changed names is still the same client
bool DemoPlanner::IsSame(const DemoPlayer& a, const DemoPlayer& b) const
{
    return (a.client >= 0 && a.client == b.client) || (!names[a.name].empty() && names[a.name] == names[b.name]);
}

// deaths by no one, team kills, grenade kills, kills of AFK victims and the deaths of the player shown aren't
bool DemoPlanner::IsFrag(const DemoKill& kill) const
{
    const DemoWatch *shown = LastAt(demo.watches, &DemoWatch::time, kill.time);

    return kill.killer.name && !kill.teamKill && kill.weapon != DemoWeapon::Grenade && kill.idle <= IDLE_VICTIM
        && !(shown && IsSame(shown->player, kill.victim));
}

bool DemoPlanner::IsStreak(const DemoKill& kill) const
{
    return AnyNear(
        kill,
        GREAT_STREAK,
        [&](const DemoKill& other) { return IsSame(other.killer, kill.killer) && IsFrag(other); }
    );
}

bool DemoPlanner::IsGreat(const DemoKill& kill) const
{
    const bool isSlow = kill.weapon == DemoWeapon::Sniper && kill.scope > GREAT_SCOPE && kill.speed <= GREAT_SPEED;

    return !isSlow || IsStreak(kill);
}

// none when the killer isn't shown and can't be filmed: their victim has to be in the demo too
std::optional<DemoSource> DemoPlanner::Source(const DemoKill& kill) const
{
    const DemoWatch *shown = LastAt(demo.watches, &DemoWatch::time, kill.time);

    if (shown && IsSame(shown->player, kill.killer)) {
        return shown->followed ? DemoSource::Followed : DemoSource::Recorder;
    }
    if (kill.killer.client >= 0 && kill.seen >= UNSHOWN_SEEN && kill.idle >= 0) {
        return DemoSource::Unshown;
    }

    return std::nullopt;
}

bool DemoPlanner::IsPlayed(const DemoKill& kill) const
{
    const std::optional<DemoSource> source = sources ? Source(kill) : std::nullopt;

    return !sources || (source && sources & 1 << static_cast<int>(*source));
}

bool DemoPlanner::IsKept(const DemoKill& kill) const
{
    return isKiller[kill.killer.name] && isVictim[kill.victim.name] && isLevel[kill.level]
        && (!wanted.weapons || wanted.weapons & 1 << static_cast<int>(kill.weapon)) && IsFrag(kill) && IsPlayed(kill)
        && (!wanted.great || IsGreat(kill));
}

std::vector<int> DemoPlanner::Frags() const
{
    std::vector<int> frags;

    for (size_t i = 0; i < demo.kills.size(); i++) {
        if (IsKept(demo.kills[i])) {
            frags.push_back(static_cast<int>(i));
        }
    }

    return frags;
}

// From before the fight a kill ends to after it: not into another round nor the
// scores of its own, in its level, and only while its killer is the one shown
Span DemoPlanner::KillSpan(const DemoKill& kill) const
{
    const DemoRound *round      = LastAt(demo.rounds, &DemoRound::start, kill.time);
    const size_t     nextLevel  = kill.level + 1;
    int              from       = demo.levels[kill.level].time;
    int              to         = nextLevel < demo.levels.size() ? demo.levels[nextLevel].time : demo.duration;
    int              fightStart = kill.fightStart;
    int              fightEnd   = kill.fightEnd;
    Span             span       = {{}, kill.time, kill.time, nullptr};

    if (round) {
        fightStart = std::max(fightStart, round->start);
        if (round->end >= kill.time) {
            fightEnd = std::clamp(round->end - AFTER, kill.time, fightEnd);
        }
    }

    if (sources && Source(kill) == DemoSource::Unshown) {
        span.clip.client = kill.killer.client;
        from             = std::max(from, kill.time - kill.seen);
    } else if (sources) {
        const DemoWatch *watch = LastAt(demo.watches, &DemoWatch::time, kill.time);

        span.shown = watch;
        from       = std::max(from, watch->time);
        if (++watch < demo.watches.data() + demo.watches.size()) {
            to = std::min(to, watch->time);
        }
    }

    span.clip.start = std::max(from, std::max(fightStart - BEFORE, kill.time - FIGHT_MOST));
    span.clip.end   = std::min(to, std::min(fightEnd + AFTER, kill.time + FIGHT_MOST));

    return span;
}

static bool IsEmpty(const DemoClip& clip)
{
    return clip.start >= clip.end;
}

// between two apart, the demo may show someone else
static bool PlaysOn(const Span& span, const Span& next)
{
    return span.clip.client == next.clip.client
        && (next.clip.start <= span.clip.end
            || (next.clip.start <= span.clip.end + JOIN_GAP && next.shown == span.shown));
}

// Adds the span of the next kill to those before, which stay in order and apart.
// After a long fight, it can start before the last ones.
static void AddSpan(std::vector<Span>& spans, Span span)
{
    if (IsEmpty(span.clip)) {
        return;
    }

    while (!spans.empty() && PlaysOn(spans.back(), span)) {
        DemoClip& clip = spans.back().clip;

        clip.start = std::min(clip.start, span.clip.start);
        clip.end   = std::max(clip.end, span.clip.end);
        clip.frags.insert(clip.frags.end(), span.clip.frags.begin(), span.clip.frags.end());
        span.clip      = std::move(clip);
        span.firstKill = spans.back().firstKill;
        spans.pop_back();
    }

    if (!spans.empty() && span.clip.start < spans.back().clip.end) {
        // one shows someone else: it goes over to the other halfway between their kills
        const int middle = (spans.back().lastKill + span.firstKill) / 2;

        span.clip.start       = std::max(span.clip.start, middle);
        spans.back().clip.end = std::min(spans.back().clip.end, middle);
        if (IsEmpty(spans.back().clip)) {
            spans.pop_back();
        }
    }
    if (!IsEmpty(span.clip)) {
        spans.push_back(std::move(span));
    }
}

std::vector<DemoClip> DemoPlanner::Clips() const
{
    std::vector<bool>     isKept(demo.kills.size());
    std::vector<Span>     spans;
    std::vector<DemoClip> clips;

    for (int frag : Frags()) {
        isKept[frag] = true;
    }

    for (size_t i = 0; i < demo.kills.size(); i++) {
        const DemoKill& kill        = demo.kills[i];
        const auto      isTheirFrag = [&](const DemoKill& other)
        { return isKept[&other - demo.kills.data()] && IsSame(other.killer, kill.killer); };

        if (isKept[i]) {
            Span span = KillSpan(kill);

            span.clip.frags = {static_cast<int>(i)};
            AddSpan(spans, std::move(span));
        } else if (kill.teamKill && kill.weapon != DemoWeapon::Grenade && IsPlayed(kill)
                   && AnyNear(kill, TEAM_KILL_NEAR, isTheirFrag)) {
            AddSpan(spans, KillSpan(kill));
        }
    }

    for (Span& span : spans) {
        clips.push_back(std::move(span.clip));
    }

    return clips;
}

std::vector<int> Demo_Frags(const DemoIndex& index, const DemoFilter& filter)
{
    return DemoPlanner(index, filter).Frags();
}

std::vector<DemoClip> Demo_PlanClips(const DemoIndex& index, const DemoFilter& filter)
{
    return DemoPlanner(index, filter).Clips();
}
