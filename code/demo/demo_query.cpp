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

// demo_query.cpp: the demos and clips the replay app asks for

#include "demo_query.h"
#include "demo_cache.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <iomanip>
#include <limits>
#include <mutex>
#include <sstream>
#include <stdexcept>
#include <thread>
#include <unordered_map>
#include <utility>

// demos shorter than this aren't listed, in msec
static constexpr int SHORT_DEMO = 5 * 60000;

// how many players the app gets to choose from at most
static constexpr size_t MOST_NAMES = 1000;

using NameCount  = std::pair<std::string, int>;
using NameCounts = std::vector<NameCount>;

static DemoSource SourceNamed(const std::string& name)
{
    if (name == "recorder") {
        return DemoSource::Recorder;
    }
    if (name == "followed") {
        return DemoSource::Followed;
    }
    if (name == "unshown") {
        return DemoSource::Unshown;
    }
    throw std::invalid_argument("There's no such source of frags: " + name);
}

static DemoWeapon WeaponNamed(const std::string& name)
{
    const std::optional<DemoWeapon> weapon = Demo_WeaponNamed(name);

    if (!weapon) {
        throw std::invalid_argument("There's no such weapon: " + name);
    }

    return *weapon;
}

DemoQuery Demo_ParseQuery(const std::vector<std::string>& fields)
{
    DemoQuery query;

    for (const std::string& field : fields) {
        const size_t      equals = field.find('=');
        const std::string key    = field.substr(0, equals);
        const std::string value  = equals == field.npos ? "" : field.substr(equals + 1);

        if (key == "search") {
            std::istringstream       words(Demo_CleanName(value));
            std::vector<std::string> search;

            for (std::string word; words >> word;) {
                search.push_back(word);
            }
            query.searches.push_back(search);
            continue;
        }
        if (key == "recorder") {
            query.recorders.push_back(Demo_CleanName(value));
            continue;
        }
        if (key == "rules") {
            query.rules = value;
            continue;
        }
        if (key == "short") {
            query.withShort = true;
            continue;
        }

        query.byFrag = true;
        if (key == "killer") {
            query.filter.killers.push_back(value);
        } else if (key == "victim") {
            query.filter.victims.push_back(value);
        } else if (key == "level") {
            query.filter.levels.push_back(value);
        } else if (key == "weapon") {
            query.filter.weapons |= 1 << static_cast<int>(WeaponNamed(value));
        } else if (key == "from") {
            query.filter.sources |= 1 << static_cast<int>(SourceNamed(value));
        } else if (key == "great") {
            query.filter.great = true;
        } else {
            throw std::invalid_argument("There's no such filter: " + key);
        }
    }

    return query;
}

// those of all its levels, "mixed" with both kinds
static std::string DemoRules(const DemoIndex& index)
{
    std::string rules;

    for (const DemoLevel& level : index.levels) {
        const std::string levelRules = Demo_LevelRules(level);

        if (rules.empty()) {
            rules = levelRules;
        } else if (!levelRules.empty() && levelRules != rules) {
            rules = "mixed";
        }
    }

    return rules;
}

// how many of the frags each of DemoIndex::names made, or was the victim of
static std::vector<int> CountFrags(const DemoIndex& index, const std::vector<int>& frags, DemoPlayer DemoKill::*player)
{
    std::vector<int> counts(index.names.size());

    for (const int frag : frags) {
        counts[(index.kills[frag].*player).name]++;
    }

    return counts;
}

static NameCounts NamesCounted(const DemoIndex& index, const std::vector<int>& counts)
{
    NameCounts named;

    for (size_t i = 1; i < counts.size(); i++) {
        if (counts[i]) {
            named.emplace_back(index.names[i], counts[i]);
        }
    }

    return named;
}

// the most first
static void Rank(NameCounts& counts)
{
    std::sort(
        counts.begin(),
        counts.end(),
        [](const NameCount& a, const NameCount& b)
        { return a.second != b.second ? a.second > b.second : a.first < b.first; }
    );
}

static std::string NamesJson(const NameCounts& counts)
{
    return JsonList(
        counts,
        [](const NameCount& count)
        { return "[" + JsonObject::Quote(count.first, true) + "," + std::to_string(count.second) + "]"; }
    );
}

// players of many demos, under any of the ways their name is written
class NameTally
{
public:
    void Add(const NameCounts& counts)
    {
        for (const auto& [name, count] : counts) {
            players.emplace(Demo_CleanName(name), NameCount(name, 0)).first->second.second += count;
        }
    }

    std::string Json() const
    {
        NameCounts ranked;

        for (const auto& [clean, player] : players) {
            ranked.push_back(player);
        }
        Rank(ranked);
        ranked.resize(std::min(ranked.size(), MOST_NAMES));

        return NamesJson(ranked);
    }

private:
    std::unordered_map<std::string, NameCount> players;
};

// Whether one of the searches has all its words in the demo's name, its levels
// or its players; found are the players they're in
static bool
IsSearched(const DemoQuery& query, const std::string& path, const DemoIndex& index, std::vector<bool>& found)
{
    std::vector<std::string> names;
    std::string              place      = Demo_CleanName(path.substr(0, path.rfind('.')));
    bool                     isSearched = false;

    for (const DemoLevel& level : index.levels) {
        place += " " + Demo_CleanName(level.map);
    }
    for (const std::string& name : index.names) {
        names.push_back(Demo_CleanName(name));
    }

    for (const std::vector<std::string>& words : query.searches) {
        std::vector<size_t> players;
        const auto          isThere = [&](const std::string& word)
        {
            const size_t before = players.size();

            if (Demo_NameHas(place, word)) {
                return true;
            }
            for (size_t i = 0; i < names.size(); i++) {
                if (Demo_NameHas(names[i], word)) {
                    players.push_back(i);
                }
            }
            return players.size() > before;
        };

        if (std::all_of(words.begin(), words.end(), isThere)) {
            isSearched = true;
            for (const size_t player : players) {
                found[player] = true;
            }
        }
    }

    return isSearched;
}

static std::string ServerName(const DemoIndex& index)
{
    static std::mutex                 one; // Info_ValueForKey's answer is in a buffer all threads share
    const std::lock_guard<std::mutex> lock(one);

    return Info_ValueForKey(index.serverInfo.c_str(), "sv_hostname");
}

static bool IsRecorder(const DemoQuery& query, const std::string& recorder)
{
    const std::string clean = Demo_CleanName(recorder);

    return query.recorders.empty()
        || std::any_of(
               query.recorders.begin(),
               query.recorders.end(),
               [&](const std::string& part) { return Demo_NameHas(clean, part); }
        );
}

namespace
{
    // what a query finds in a demo
    struct Finding {
        std::string json; // empty for a demo that isn't listed
        std::string recorder;
        NameCounts  fraggers; // to choose from, so whichever are chosen
        NameCounts  victims;
    };
} // namespace

static Finding FindInDemo(const DemoEntry& demo, const DemoQuery& query)
{
    const DemoIndex   index = Demo_UnpackIndex(*demo.packed);
    const std::string rules = DemoRules(index);
    std::vector<bool> searched(index.names.size());
    std::vector<int>  frags;
    NameCounts        players;
    Finding           finding;
    int               length = 0;

    finding.recorder = index.names[index.recorder.name];
    if (!IsRecorder(query, finding.recorder) || (!query.rules.empty() && rules != query.rules && rules != "mixed")
        || (index.duration < SHORT_DEMO && !query.withShort)
        || (!query.searches.empty() && !IsSearched(query, demo.path, index, searched))) {
        return finding;
    }

    for (const DemoClip& clip : Demo_PlanClips(index, query.filter)) {
        frags.insert(frags.end(), clip.frags.begin(), clip.frags.end());
        length += clip.end - clip.start;
    }
    if (frags.empty() && (query.byFrag || index.duration < SHORT_DEMO)) {
        return finding;
    }

    // the players a frag filter leaves, or a search finds
    const std::vector<int> counts = CountFrags(index, frags, &DemoKill::killer);
    for (size_t i = 1; i < counts.size(); i++) {
        if (query.byFrag ? counts[i] > 0 : searched[i]) {
            players.emplace_back(index.names[i], counts[i]);
        }
    }
    Rank(players);

    DemoFilter ofAnyone = query.filter;
    ofAnyone.victims.clear();
    finding.victims = NamesCounted(index, CountFrags(index, Demo_Frags(index, ofAnyone), &DemoKill::victim));

    DemoFilter byAnyone = query.filter;
    byAnyone.killers    = {"*"}; // while they're shown, as theirs are
    finding.fraggers    = NamesCounted(index, CountFrags(index, Demo_Frags(index, byAnyone), &DemoKill::killer));

    const auto map = [](const DemoLevel& level) { return JsonObject::Quote(level.map, true); };
    finding.json   = JsonObject()
                       .Path("path", demo.path)
                       .Number("date", demo.date)
                       .Number("duration", index.duration)
                       .Text("recorder", finding.recorder)
                       .Json("levels", JsonList(index.levels, map))
                       .Text("rules", rules)
                       .Text("server", ServerName(index))
                       .Number("frags", static_cast<int64_t>(frags.size()))
                       .Number("length", length)
                       .Json("players", NamesJson(players))
                       .End();

    return finding;
}

// in all those with an index, on all cores
static std::vector<Finding> FindInDemos(const std::vector<DemoEntry>& demos, const DemoQuery& query)
{
    std::vector<Finding>     findings(demos.size());
    std::vector<std::thread> threads(std::max(1u, std::thread::hardware_concurrency()));
    std::atomic<size_t>      next = 0;

    for (std::thread& thread : threads) {
        thread = std::thread(
            [&]
            {
                for (size_t i = next++; i < demos.size(); i = next++) {
                    if (demos[i].packed) {
                        findings[i] = FindInDemo(demos[i], query);
                    }
                }
            }
        );
    }
    for (std::thread& thread : threads) {
        thread.join();
    }

    return findings;
}

void Demo_AnswerQuery(JsonObject& answer, const std::vector<DemoEntry>& demos, const DemoQuery& query)
{
    std::vector<std::string> listed;
    NameTally                fraggers, victims, recorders;

    for (Finding& finding : FindInDemos(demos, query)) {
        fraggers.Add(finding.fraggers);
        victims.Add(finding.victims);
        if (!finding.recorder.empty()) {
            recorders.Add({
                {finding.recorder, 1}
            });
        }
        if (!finding.json.empty()) {
            listed.push_back(std::move(finding.json));
        }
    }

    answer.Json("demos", JsonList(listed, [](const std::string& json) { return json; }))
        .Json("fraggers", fraggers.Json())
        .Json("victims", victims.Json())
        .Json("recorders", recorders.Json());
}

void Demo_AnswerClips(JsonObject& answer, const DemoIndex& index, const DemoFilter& filter)
{
    const auto fragJson = [&](int frag)
    {
        const DemoKill& kill = index.kills[frag];

        return JsonObject()
            .Number("time", kill.time)
            .Text("killer", index.names[kill.killer.name])
            .Text("victim", index.names[kill.victim.name])
            .Text("weapon", Demo_WeaponName(kill.weapon))
            .End();
    };
    const auto clipJson = [&](const DemoClip& clip)
    {
        return JsonObject()
            .Number("start", clip.start)
            .Number("end", clip.end)
            .Text("view", clip.client < 0 ? "recorded" : "behind")
            .Number("client", clip.client)
            .Json("frags", JsonList(clip.frags, fragJson))
            .End();
    };

    answer.Json("clips", JsonList(Demo_PlanClips(index, filter), clipJson));
}

std::string Demo_Events(const DemoIndex& index)
{
    std::ostringstream out;

    out << std::setprecision(std::numeric_limits<float>::max_digits10); // each float comes back the same
    for (const DemoRound& round : index.rounds) {
        out << "round " << round.start << '\n';
    }
    for (const DemoKill& kill : index.kills) {
        out << "death " << kill.time << ' ' << kill.victim.client << '\n';
    }
    for (const DemoShot& shot : index.shots) {
        bool isNumbers = true; // those of a broken demo may not be

        Demo_ShotNumbers(shot, [&](auto number) { isNumbers &= std::isfinite(static_cast<float>(number)); });
        if (isNumbers) {
            out << "shot";
            Demo_ShotNumbers(shot, [&](auto number) { out << ' ' << number; });
            out << '\n';
        }
    }
    out << "end " << index.duration << '\n';
    return out.str();
}
