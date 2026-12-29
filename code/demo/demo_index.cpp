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

// demo_index.cpp: reads a demo the way the client does (cl_parse.cpp), with its
// own state, and lists what happens in it

#include "demo_index.h"
#include "demo_obituary.h"
#include "demo_roster.h"
#include "../qcommon/bg_compat.h"
#include "../fgame/bg_public.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <memory>
#include <unordered_map>

// a scope's field of view is 20, against 80 without
static constexpr float SCOPE_FOV = 60;

// the bones that turn with a player's view (head, torso, arms, pelvis); the pelvis rolls as they lean
static constexpr int BODY_BONES = 4;
static constexpr int PELVIS     = 3;

// how far across from a player's origin, and how far below and above it, a shot goes through them
static constexpr float SHOT_HIT_ACROSS = 32;
static constexpr float SHOT_HIT_DOWN   = 16;
static constexpr float SHOT_HIT_UP     = 112;

// how far across from their origin a player's shots start at most: 99% of 178,000 within 24, and further ones as
// often at any distance, of others who aren't in the demo then
static constexpr float SHOT_FROM = 32;

// the shots of a fight are at most this far apart, in msec
static constexpr int FIGHT_GAP = 3000;

// Whether a shot had a scope on: it goes this near to the aim, in degrees, or this far and not much off it. Right
// for 88% of 2,862 shots of players whose scope the demo has, and 89% of those that hit.
static constexpr float SCOPED_AWAY     = 0.4f;
static constexpr float SCOPED_FAR      = 1200;
static constexpr float SCOPED_FAR_AWAY = 1.5f;

// No one runs or turns this fast with a scope on (95% of their snapshots, in degrees a second), so it came on once
// they no longer did, this long before the shot, in msec: half of 1,644 real ones came on within 0.3 s of that
static constexpr float SCOPE_RUN   = 150;
static constexpr float SCOPE_TURN  = 120;
static constexpr int   SCOPE_LEAST = 350;
static constexpr int   SCOPE_MOST  = 2550;
// and it's back on at the earliest this long after the shot before
static constexpr int   SCOPE_AGAIN = 800;

// how long a bullet's pain animation can play on a still player without counting as their input, in msec
static constexpr int HIT_PAIN = 1000;

namespace
{
    struct Snapshot {
        bool                         valid      = false;
        unsigned                     messageNum = 0;
        int                          time       = 0;
        int                          flags      = 0;
        int                          shown      = -1; // the player it shows, -1 in free view
        playerState_t                ps         = {};
        std::vector<entityState_t>   entities;
        std::array<int, MAX_CLIENTS> players = {}; // where each is in entities, -1 when they aren't

        // null when they aren't in it
        const entityState_t *Player(int client) const
        {
            return players[client] < 0 ? nullptr : &entities[players[client]];
        }

        // After a level change, some servers send entities out of order and old
        // copies of players after the real ones
        void FindPlayers()
        {
            players.fill(-1);
            for (size_t i = entities.size(); i > 0; i--) {
                if (entities[i - 1].number < MAX_CLIENTS) {
                    players[entities[i - 1].number] = static_cast<int>(i - 1);
                }
            }
        }

        template<typename Function>
        void ForEachPlayer(Function function) const
        {
            for (int client = 0; client < MAX_CLIENTS; client++) {
                if (const entityState_t *player = Player(client)) {
                    function(*player);
                }
            }
        }
    };

    struct PlayerTrack {
        int  team            = TEAM_NONE; // as last seen
        bool hasScopedGun    = false;     // last weapon entity seen on them was a scoped rifle
        int  inputTime       = 0;         // the last snapshot that shows them giving input
        int  seenSince       = 0;         // the first of the snapshots they're in without a break
        int  hurryTime       = 0;         // the last snapshot they ran or turned too fast in to have a scope on
        int  shotTime        = -SCOPE_AGAIN;
        int  hitTime         = -HIT_PAIN; // the last snapshot a shot went through them
        int  animTime        = -1;        // the last snapshot only their animations changed
        int  beforeAnimInput = 0;         // inputTime before that change
    };

    struct PendingKill {
        DemoKill    kill;
        std::string killerName; // as the message has it
    };

    class DemoReader
    {
    public:
        // false when the message is broken
        bool ReadMessage(unsigned number, msg_t *msg);
        DemoIndex Finish();

    private:
        bool ReadGamestate(msg_t *msg);
        bool ReadSnapshot(msg_t *msg);
        bool ReadEntities(msg_t *msg, Snapshot *from);
        void ReadCGMessages(msg_t *msg);
        void ReadBullet(msg_t *msg, bool canBeScoped);
        void ReadPellets(msg_t *msg);

        void RunCommand(const char *command);
        void RunPrint(const char *message);
        void SetConfigstring(int number, const std::string& value);

        void AdvanceTime(int serverTime);
        void TellPending();
        void ReadChanges();
        void AddKill(const std::string& text);
        void FinishKill(PendingKill& pending);
        void UpdatePlayers();
        void CountRulesSpeed();
        void AddShot(const vec3_t start, const vec3_t end, bool canBeScoped);
        void SetHit(DemoShot& shot) const;
        void SetAim(DemoShot& shot, int which, const Snapshot& snapshot) const;
        bool HasScopedGun(int client) const;

        Snapshot *FindSnapshot(unsigned number);
        int       ShownBy(const playerState_t& ps) const;
        bool      IsTeamKill(int killer, int victim) const;
        int       NameId(const std::string& name);

        DemoIndex                            index;
        std::unordered_map<std::string, int> nameIds = {
            {"", 0}
        };
        DemoRoster roster;

        // as the last gamestate and the commands since have them
        std::vector<std::string>   configstrings = std::vector<std::string>(MAX_CONFIGSTRINGS);
        std::vector<entityState_t> baselines     = std::vector<entityState_t>(MAX_GENTITIES);
        std::string                bigConfigstring;
        int                        clientNum       = -1;
        int                        commandSequence = 0;

        unsigned  messageNum = 0;
        Snapshot  snapshots[PACKET_BACKUP];
        Snapshot  next;           // the one being read
        Snapshot *last = nullptr; // the last valid one of the level

        bool started   = false; // at the first active snapshot, as in the client
        int  startTime = 0;
        int  now       = 0;

        // what comes between two snapshots is told with the second one
        bool                     levelStarts = false;
        std::vector<PendingKill> pendingKills;
        std::string              pendingResult;

        PlayerTrack players[MAX_CLIENTS];
        int         unscopedTime = 0; // the last snapshot of the player shown without a scope on
        size_t      aimedShots   = 0; // the shots whose aim in the snapshot after is set
    };
} // namespace

static bool IsOverread(const msg_t *msg)
{
    return msg->readcount > static_cast<int>(msg->cursize);
}

static bool IsClient(int client)
{
    return client >= 0 && client < MAX_CLIENTS;
}

// the next word of a command, or what's between quotes
static std::string NextArgument(const char *& s)
{
    while (*s && static_cast<unsigned char>(*s) <= ' ') {
        s++;
    }

    const bool  quoted = *s == '"';
    const char *begin  = quoted ? ++s : s;

    while (*s && (quoted ? *s != '"' : static_cast<unsigned char>(*s) > ' ')) {
        s++;
    }

    const std::string argument(begin, s);
    if (*s) {
        s++;
    }

    return argument;
}

static std::string InfoValue(const std::string& info, const char *key)
{
    return Info_ValueForKey(info.c_str(), key);
}

int DemoReader::NameId(const std::string& name)
{
    const auto [it, isNew] = nameIds.emplace(name, static_cast<int>(index.names.size()));

    if (isNew) {
        index.names.push_back(name);
    }

    return it->second;
}

bool DemoReader::ReadMessage(unsigned number, msg_t *msg)
{
    messageNum = number;

    MSG_Bitstream(msg);
    MSG_ReadLong(msg); // reliable acknowledge

    while (!IsOverread(msg)) {
        switch (MSG_ReadByte(msg)) {
        case svc_EOF:
            return true;
        case svc_nop:
            break;
        case svc_serverCommand:
            {
                const int   sequence = MSG_ReadLong(msg);
                const char *command  = MSG_ReadScrambledString(msg);

                if (sequence > commandSequence) {
                    commandSequence = sequence;
                    RunCommand(command);
                }
            }
            break;
        case svc_gamestate:
            if (!ReadGamestate(msg)) {
                return false;
            }
            break;
        case svc_snapshot:
            if (!ReadSnapshot(msg)) {
                return false;
            }
            break;
        case svc_centerprint:
            MSG_ReadScrambledString(msg);
            break;
        case svc_locprint:
            MSG_ReadShort(msg);
            MSG_ReadShort(msg);
            MSG_ReadScrambledString(msg);
            break;
        case svc_cgameMessage:
            // the last of the message
            ReadCGMessages(msg);
            return true;
        default:
            return false;
        }
    }

    return false;
}

bool DemoReader::ReadGamestate(msg_t *msg)
{
    DemoRoster::Names names;

    std::fill(configstrings.begin(), configstrings.end(), std::string());
    std::fill(baselines.begin(), baselines.end(), entityState_t {});
    commandSequence = MSG_ReadLong(msg);

    for (int command = MSG_ReadByte(msg); command != svc_EOF; command = MSG_ReadByte(msg)) {
        if (command == svc_configstring) {
            const size_t number = CPT_NormalizeConfigstring(MSG_ReadShort(msg));

            if (number >= MAX_CONFIGSTRINGS) {
                return false;
            }
            configstrings[number] = MSG_ReadScrambledBigString(msg);
        } else if (command == svc_baseline) {
            const int     number = MSG_ReadEntityNum(msg);
            entityState_t null;

            MSG_GetNullEntityState(&null);
            MSG_ReadDeltaEntity(msg, &null, &baselines[number], number, 0);
        } else {
            return false;
        }
    }

    clientNum = MSG_ReadLong(msg);
    MSG_ReadLong(msg); // checksum feed
    if (IsOverread(msg) || !IsClient(clientNum)) {
        return false;
    }

    for (int i = 0; i < MAX_CLIENTS; i++) {
        names[i]                = InfoValue(configstrings[CS_PLAYERS + i], "name");
        players[i].team         = TEAM_NONE;
        players[i].hasScopedGun = false;
    }
    roster.SetNames(names);

    if (index.serverInfo.empty()) {
        index.serverInfo = configstrings[CS_SERVERINFO];
    }
    if (!index.recorder.name) {
        index.recorder = {clientNum, NameId(names[clientNum])};
    }
    last        = nullptr;
    levelStarts = true;
    aimedShots  = index.shots.size();

    return true;
}

void DemoReader::RunCommand(const char *command)
{
    const std::string name     = NextArgument(command);
    const std::string argument = NextArgument(command);

    if (name == "print") {
        RunPrint(argument.c_str());
    } else if (name == "cs") {
        SetConfigstring(atoi(argument.c_str()), NextArgument(command));
    } else if (name == "bcs0") {
        // one too long for a command comes in parts
        bigConfigstring = NextArgument(command);
    } else if (name == "bcs1") {
        bigConfigstring += NextArgument(command);
    } else if (name == "bcs2") {
        SetConfigstring(atoi(argument.c_str()), bigConfigstring + NextArgument(command));
    }
}

void DemoReader::SetConfigstring(int number, const std::string& value)
{
    const size_t normalized = CPT_NormalizeConfigstring(number);
    const int    client     = static_cast<int>(normalized) - CS_PLAYERS;

    if (normalized >= MAX_CONFIGSTRINGS || value.size() >= BIG_INFO_STRING) {
        return;
    }

    configstrings[normalized] = value;
    if (IsClient(client)) {
        roster.SetName(client, InfoValue(value, "name"));
        if (value.empty()) {
            // whoever comes next there isn't seen yet
            players[client].team         = TEAM_NONE;
            players[client].hasScopedGun = false;
        }
    }
}

// Kills come in red, and nothing else does; the results of rounds and players
// joining in white
void DemoReader::RunPrint(const char *message)
{
    static const char *const joins[] = {
        " has entered the battle", " has joined the Allies", " has joined the Axis", " is preparing for deployment"};

    if (!message[0]) {
        return;
    }

    const std::string text(message + 1, strcspn(message + 1, "\n"));

    if (message[0] == HUD_MESSAGE_CHAT_RED[0]) {
        AddKill(text);
        return;
    }
    if (message[0] != HUD_MESSAGE_WHITE[0]) {
        return;
    }
    if (text == "Axis win!" || text == "Allies win!" || text == "It's a draw!") {
        pendingResult = text;
        return;
    }

    // a demo starts at the first full snapshot after the gamestate: the infos
    // of those who joined in between aren't in it
    for (const std::string join : joins) {
        if (text.size() > join.size() && !text.compare(text.size() - join.size(), join.size(), join)) {
            roster.Learn(text.substr(0, text.size() - join.size()));
        }
    }
}

// The message of a team kill reads like any other. Everyone can be on one team,
// as in practice on objective maps: the game takes those kills off too.
bool DemoReader::IsTeamKill(int killer, int victim) const
{
    return IsClient(killer) && IsClient(victim) && killer != victim && players[killer].team != TEAM_NONE
        && players[killer].team == players[victim].team
        && atoi(InfoValue(configstrings[CS_SERVERINFO], "g_gametype").c_str()) >= GT_TEAM;
}

void DemoReader::AddKill(const std::string& text)
{
    const DemoObituary obituary = Demo_ReadObituary(text, roster);
    const int          killer   = obituary.killer.client;
    const int          victim   = obituary.victim.client;
    PendingKill        pending;

    pending.kill.killer   = {killer, NameId(roster.Identity(killer, obituary.killer.name))};
    pending.kill.victim   = {victim, NameId(roster.Identity(victim, obituary.victim.name))};
    pending.kill.weapon   = obituary.weapon;
    pending.kill.text     = text;
    pending.kill.teamKill = IsTeamKill(killer, victim);
    pending.killerName    = obituary.killer.name;
    pendingKills.push_back(pending);
}

// What the snapshots tell of a kill: its message comes with the one of the
// shot, right before it, so the last one is as it was before the shot
void DemoReader::FinishKill(PendingKill& pending)
{
    DemoKill& kill  = pending.kill;
    const int shown = next.valid ? next.shown : -1;

    kill.time  = now;
    kill.level = static_cast<int>(index.levels.size()) - 1;

    // messages only have names: with two players of that name, it's the one shown
    if (IsClient(shown) && kill.killer.client != shown && !pending.killerName.empty()
        && pending.killerName == roster.Name(shown)) {
        kill.killer   = {shown, NameId(roster.Identity(shown, pending.killerName))};
        kill.teamKill = IsTeamKill(shown, kill.victim.client);
    }

    if (last) {
        if (IsClient(shown) && kill.killer.client == shown && last->shown == shown) {
            kill.scope = last->ps.fov < SCOPE_FOV ? now - unscopedTime : 0;
            kill.speed = static_cast<int>(std::hypot(next.ps.velocity[0], next.ps.velocity[1]) + 0.5f);
        }
        if (IsClient(kill.killer.client) && last->Player(kill.killer.client)) {
            kill.seen = last->time - players[kill.killer.client].seenSince;
        }
        if (IsClient(kill.victim.client) && last->Player(kill.victim.client)) {
            kill.idle = last->time - players[kill.victim.client].inputTime;
        }
    }

    index.kills.push_back(kill);
}

void DemoReader::TellPending()
{
    if (levelStarts) {
        levelStarts = false;
        index.levels.push_back({now, InfoValue(configstrings[CS_SERVERINFO], "mapname")});
        index.rounds.push_back({now});
    }

    for (PendingKill& pending : pendingKills) {
        FinishKill(pending);
    }
    pendingKills.clear();

    if (!pendingResult.empty() && index.rounds.back().end < 0) {
        index.rounds.back().end    = now;
        index.rounds.back().result = pendingResult;
    }
    pendingResult.clear();
}

Snapshot *DemoReader::FindSnapshot(unsigned number)
{
    Snapshot& snapshot = snapshots[number & PACKET_MASK];

    return snapshot.valid && snapshot.messageNum == number ? &snapshot : nullptr;
}

int DemoReader::ShownBy(const playerState_t& ps) const
{
    const int flags = CPT_NormalizePlayerStateFlags(ps.net_pm_flags);

    if (flags & PMF_CAMERA_VIEW) {
        return IsClient(ps.stats[STAT_INFOCLIENT]) ? ps.stats[STAT_INFOCLIENT] : -1;
    }

    return flags & PMF_SPECTATING ? -1 : clientNum;
}

void DemoReader::AdvanceTime(int serverTime)
{
    if (!started && next.valid && !(next.flags & SNAPFLAG_NOT_ACTIVE)) {
        started   = true;
        startTime = serverTime;
    }
    if (started) {
        // a broken one can be anything: half of what an int holds leaves room to add to it
        now = static_cast<int>(std::clamp<int64_t>(int64_t(serverTime) - startTime, now, INT_MAX / 2));
    }
}

bool DemoReader::ReadSnapshot(msg_t *msg)
{
    server_sound_t sounds[MAX_SERVER_SOUNDS];
    byte           areas[MAX_MAP_AREA_BYTES];
    int            numSounds;

    const int serverTime = MSG_ReadLong(msg);
    MSG_ReadByte(msg); // time residual
    const int delta     = MSG_ReadByte(msg);
    const int flags     = MSG_ReadByte(msg);
    const int areaBytes = MSG_ReadByte(msg);
    Snapshot *from      = delta > 0 ? FindSnapshot(messageNum - delta) : nullptr;

    if (clientNum < 0 || areaBytes > MAX_MAP_AREA_BYTES) {
        return false;
    }
    MSG_ReadData(msg, areas, areaBytes);

    // one that builds on a snapshot the demo doesn't have is only read to get past it
    next.valid      = !delta || from;
    next.messageNum = messageNum;
    next.flags      = flags;
    MSG_ReadDeltaPlayerstate(msg, from ? &from->ps : nullptr, &next.ps, 0);
    if (!ReadEntities(msg, from)) {
        return false;
    }
    MSG_ReadSounds(msg, sounds, &numSounds);
    if (IsOverread(msg)) {
        return false;
    }

    AdvanceTime(serverTime);
    next.time  = now;
    next.shown = ShownBy(next.ps);

    if (started) {
        TellPending();
    }
    if (next.valid) {
        Snapshot& kept = snapshots[messageNum & PACKET_MASK];

        if (started) {
            ReadChanges();
            last = &kept;
        }
        std::swap(kept, next);
    }

    return true;
}

bool DemoReader::ReadEntities(msg_t *msg, Snapshot *from)
{
    entityState_t       *unread = from ? from->entities.data() : nullptr;
    entityState_t *const end    = from ? unread + from->entities.size() : nullptr;

    next.entities.clear();
    for (;;) {
        const int number = MSG_ReadEntityNum(msg);

        if (IsOverread(msg) || next.entities.size() >= MAX_GENTITIES) {
            return false;
        }

        // those it skips are as they were, up to the end, which is the highest number
        entityState_t *skipped =
            std::find_if(unread, end, [&](const entityState_t& entity) { return entity.number >= number; });
        next.entities.insert(next.entities.end(), unread, skipped);
        unread = skipped;
        if (number == ENTITYNUM_NONE) {
            next.FindPlayers();
            return true;
        }

        entityState_t& base = unread != end && unread->number == number ? *unread++ : baselines[number];
        entityState_t& read = next.entities.emplace_back();
        MSG_ReadDeltaEntity(msg, &base, &read, number, 0);
        if (read.number == ENTITYNUM_NONE) {
            // it's gone
            next.entities.pop_back();
        }
    }
}

// what's new in the next snapshot since the last one
void DemoReader::ReadChanges()
{
    if (last && (next.flags ^ last->flags) & SNAPFLAG_SERVERCOUNT) {
        // the level restarted
        index.rounds.push_back({now});
    }

    if (!last || last->shown != next.shown) {
        const int  shown    = next.shown;
        const bool followed = shown >= 0 && CPT_NormalizePlayerStateFlags(next.ps.net_pm_flags) & PMF_CAMERA_VIEW;

        index.watches.push_back({
            now, {shown, NameId(roster.Identity(shown, roster.Name(shown)))},
             followed
        });
        unscopedTime = now;
    }
    if (next.ps.fov >= SCOPE_FOV) {
        unscopedTime = now;
    }

    for (; aimedShots < index.shots.size(); aimedShots++) {
        SetAim(index.shots[aimedShots], 2, next);
    }

    CountRulesSpeed();
    UpdatePlayers();
}

// Whether a player stood still since the last snapshot: same position, facing,
// look bones and posture, not crouched or leaning
static bool IsStill(const entityState_t& before, const entityState_t& now)
{
    vec3_t mins, maxs;

    IntegerToBoundingBox(now.solid, mins, maxs);
    return now.solid == before.solid && maxs[2] > CROUCH_RUN_MAXS_Z && !now.bone_angles[PELVIS][ROLL]
        && !memcmp(now.netorigin, before.netorigin, sizeof(vec3_t))
        && !memcmp(now.netangles, before.netangles, sizeof(vec3_t))
        && !memcmp(now.bone_angles, before.bone_angles, BODY_BONES * sizeof(vec3_t));
}

static bool SameAnims(const entityState_t& before, const entityState_t& now)
{
    for (int i = 0; i < MAX_FRAMEINFOS; i++) {
        if (now.frameInfo[i].index != before.frameInfo[i].index) {
            return false;
        }
    }
    return true;
}

static float DistanceAcross(const vec3_t a, const vec3_t b)
{
    return std::hypot(a[0] - b[0], a[1] - b[1]);
}

static bool IsHurrying(const entityState_t& before, const entityState_t& now, int msec)
{
    const float seconds = std::max(msec, 1) / 1000.0f;

    return DistanceAcross(now.origin, before.origin) > SCOPE_RUN * seconds
        || std::fabs(AngleSubtract(now.angles[YAW], before.angles[YAW])) > SCOPE_TURN * seconds;
}

void DemoReader::UpdatePlayers()
{
    // the recorder's stats stay theirs while they follow someone
    const int ownTeam = next.ps.stats[STAT_TEAM];

    if (ownTeam == TEAM_ALLIES || ownTeam == TEAM_AXIS) {
        players[clientNum].team = ownTeam;
    }

    next.ForEachPlayer(
        [&](const entityState_t& entity)
        {
            PlayerTrack&         player = players[entity.number];
            const entityState_t *before = last ? last->Player(entity.number) : nullptr;

            if (entity.eFlags & EF_ALLIES) {
                player.team = TEAM_ALLIES;
            } else if (entity.eFlags & EF_AXIS) {
                player.team = TEAM_AXIS;
            }
            if (entity.eFlags & EF_DEAD) {
                player.hasScopedGun = false;
            }
            if (!before) {
                player.seenSince = now;
            }
            if (!before || IsHurrying(*before, entity, next.time - last->time)) {
                player.hurryTime = now;
            }
            if (!before || !IsStill(*before, entity)) {
                player.inputTime = now;
                player.animTime  = -1;
            } else if (!SameAnims(*before, entity) && now - player.hitTime > HIT_PAIN) {
                // a pain flinch from taking a shot isn't input; a hit in this same packet clears it in AddShot
                player.beforeAnimInput = player.inputTime;
                player.animTime        = now;
                player.inputTime       = now;
            }
        }
    );

    // remember each living player's last-seen weapon so PVS-dropped gun entities still know scoped rifles
    bool sawWeapon[MAX_CLIENTS] = {};
    bool sawScoped[MAX_CLIENTS] = {};
    for (const entityState_t& entity : next.entities) {
        if (!IsClient(entity.parent) || entity.modelindex <= 0 || entity.modelindex >= MAX_MODELS) {
            continue;
        }
        const char *model = configstrings[CS_MODELS + entity.modelindex].c_str();
        if (Q_stricmpn(model, "models/weapons/", 15)) {
            continue;
        }
        sawWeapon[entity.parent] = true;
        if (Q_stristr(model, "sniper") || Q_stristr(model, "springfield")) {
            sawScoped[entity.parent] = true;
        }
    }
    for (int i = 0; i < MAX_CLIENTS; i++) {
        if (sawWeapon[i]) {
            players[i].hasScopedGun = sawScoped[i];
        }
    }
}

// Realism servers change the top speeds: 233 with the StG 44 and the BAR and
// 275 with the rest, against 244 to 271 on default ones, all at 0.6 when
// walking or crouched. The speeds below are only given by one kind of server,
// from 4,453 levels told apart by the damage of hits; 275, 165 and 99 are by
// both. In the air the top speed reads 220.
void DemoReader::CountRulesSpeed()
{
    const int flags = CPT_NormalizePlayerStateFlags(next.ps.net_pm_flags);

    if (next.ps.pm_type != PM_NORMAL || flags & PMF_SPECTATING || next.ps.groundEntityNum == ENTITYNUM_NONE) {
        return;
    }

    switch (next.ps.speed) {
    case 233:
    case 139:
    case 83:
        index.levels.back().realismTicks++;
        break;
    case 271:
    case 262:
    case 257:
    case 244:
    case 240:
    case 162:
    case 157:
    case 154:
    case 146:
    case 144:
    case 132:
    case 97:
    case 94:
    case 88:
    case 86:
    case 79:
        index.levels.back().defaultTicks++;
        break;
    }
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

static void ReadCoords(msg_t *msg, vec3_t coords)
{
    for (int i = 0; i < 3; i++) {
        coords[i] = MSG_ReadCoord(msg);
    }
}

// reads past fields: v is coordinates, b a byte, s a short, t a text, and a digit as many bits
static void SkipFields(msg_t *msg, const char *fields)
{
    vec3_t coords;

    for (; *fields; fields++) {
        switch (*fields) {
        case 'v':
            ReadCoords(msg, coords);
            break;
        case 'b':
            MSG_ReadByte(msg);
            break;
        case 's':
            MSG_ReadShort(msg);
            break;
        case 't':
            MSG_ReadString(msg);
            break;
        default:
            MSG_ReadBits(msg, *fields - '0');
            break;
        }
    }
}

// The messages for the client's game, as CG_ParseCGMessage_ver_6 reads them:
// the shots are in them
void DemoReader::ReadCGMessages(msg_t *msg)
{
    do {
        switch (MSG_ReadBits(msg, 6)) {
        case CGM6_BULLET_1:
            SkipFields(msg, "v"); // the barrel
            [[fallthrough]];
        case CGM6_BULLET_2:
            ReadBullet(msg, true);
            break;
        case CGM6_BULLET_NO_BARREL_1:
            SkipFields(msg, "v");
            [[fallthrough]];
        case CGM6_BULLET_NO_BARREL_2:
        case CGM6_BULLET_5: // under water
            ReadBullet(msg, false);
            break;
        case CGM6_BULLET_3:
            SkipFields(msg, "v6");
            [[fallthrough]];
        case CGM6_BULLET_4:
            ReadPellets(msg);
            break;
        case CGM6_BULLET_6:
        case CGM6_BULLET_7:
        case CGM6_BULLET_8:
        case CGM6_BULLET_9:
        case CGM6_BULLET_10:
            SkipFields(msg, "vb1");
            break;
        case CGM6_MELEE_IMPACT:
            SkipFields(msg, "vv");
            break;
        case CGM6_EXPLOSION_EFFECT_1:
        case CGM6_EXPLOSION_EFFECT_2:
            SkipFields(msg, "v");
            break;
        case CGM6_MAKE_EFFECT_1:
        case CGM6_MAKE_EFFECT_2:
        case CGM6_MAKE_EFFECT_3:
        case CGM6_MAKE_EFFECT_4:
        case CGM6_MAKE_EFFECT_5:
        case CGM6_MAKE_EFFECT_6:
        case CGM6_MAKE_EFFECT_7:
        case CGM6_MAKE_EFFECT_8:
        case CGM6_MAKE_CRATE_DEBRIS:
        case CGM6_MAKE_WINDOW_DEBRIS:
            SkipFields(msg, "vb");
            break;
        case CGM6_HUDDRAW_SHADER:
        case CGM6_HUDDRAW_STRING:
        case CGM6_HUDDRAW_FONT:
            SkipFields(msg, "bt");
            break;
        case CGM6_HUDDRAW_ALIGN:
            SkipFields(msg, "b22");
            break;
        case CGM6_HUDDRAW_RECT:
            SkipFields(msg, "bssss");
            break;
        case CGM6_HUDDRAW_VIRTUALSIZE:
            SkipFields(msg, "b1");
            break;
        case CGM6_HUDDRAW_COLOR:
            SkipFields(msg, "bbbb");
            break;
        case CGM6_HUDDRAW_ALPHA:
            SkipFields(msg, "bb");
            break;
        case CGM6_NOTIFY_HIT:
        case CGM6_NOTIFY_KILL:
            break;
        case CGM6_VOICE_CHAT:
            SkipFields(msg, "v16t");
            break;
        default:
            // not known: what follows can't be read
            return;
        }
    } while (MSG_ReadBits(msg, 1) && !IsOverread(msg));
}

void DemoReader::ReadBullet(msg_t *msg, bool canBeScoped)
{
    vec3_t start, end;

    ReadCoords(msg, start);
    ReadCoords(msg, end);
    SkipFields(msg, "1");
    if (!IsOverread(msg)) {
        AddShot(start, end, canBeScoped);
    }
}

// a shotgun's are one shot
void DemoReader::ReadPellets(msg_t *msg)
{
    vec3_t start, end;

    ReadCoords(msg, start);
    SkipFields(msg, "1");
    const int count = MSG_ReadBits(msg, 6);
    for (int i = 0; i < count; i++) {
        ReadCoords(msg, end);
    }
    if (count && !IsOverread(msg)) {
        AddShot(start, end, false);
    }
}

static bool IsScoped(const DemoShot& shot)
{
    const vec3_t angles = {shot.aims[1][PITCH], shot.aims[1][YAW], 0};
    vec3_t       aim, line;

    AngleVectors(angles, aim, nullptr, nullptr);
    VectorSubtract(shot.point, shot.start, line);

    const float distance = VectorNormalize(line);
    const float away     = RAD2DEG(std::acos(std::min(DotProduct(aim, line), 1.0f)));

    return away < SCOPED_AWAY || (distance >= SCOPED_FAR && away < SCOPED_FAR_AWAY);
}

// The shooter is whoever stands where it starts: their eyes
void DemoReader::AddShot(const vec3_t start, const vec3_t end, bool canBeScoped)
{
    DemoShot shot;
    float    nearest = SHOT_FROM;

    if (!last) {
        return;
    }

    last->ForEachPlayer(
        [&](const entityState_t& entity)
        {
            const float distance = DistanceAcross(entity.origin, start);

            if (distance < nearest && !(entity.eFlags & EF_DEAD)) {
                nearest     = distance;
                shot.client = entity.number;
            }
        }
    );
    if (shot.client < 0) {
        return;
    }

    shot.time      = last->time;
    shot.scopedGun = canBeScoped && HasScopedGun(shot.client);
    VectorCopy(start, shot.start);
    VectorCopy(end, shot.end);
    SetHit(shot);

    SetAim(shot, 1, *last);
    if (const Snapshot *before = FindSnapshot(last->messageNum - 1)) {
        const entityState_t *from = before->Player(shot.client);

        SetAim(shot, 0, *before);
        if (from && last->time > before->time) {
            shot.speed =
                DistanceAcross(last->Player(shot.client)->origin, from->origin) * 1000 / (last->time - before->time);
        }
    }

    PlayerTrack& shooter = players[shot.client];
    shooter.inputTime    = shot.time;
    shooter.animTime     = -1;
    if (shot.hitClient >= 0) {
        PlayerTrack& hit = players[shot.hitClient];

        hit.hitTime = shot.time;
        if (hit.animTime == shot.time) {
            hit.inputTime = hit.beforeAnimInput;
            hit.animTime  = -1;
        }
    }
    if (shot.scopedGun && IsScoped(shot)) {
        const int from = std::max(shooter.hurryTime, shooter.shotTime + SCOPE_AGAIN);

        shot.scopeTime = std::clamp(from, shot.time - SCOPE_MOST, shot.time - SCOPE_LEAST);
    }
    shooter.shotTime = shot.time;
    index.shots.push_back(shot);
}

bool DemoReader::HasScopedGun(int client) const
{
    bool sawWeapon = false;

    for (const entityState_t& entity : last->entities) {
        if (entity.parent != client || entity.modelindex <= 0 || entity.modelindex >= MAX_MODELS) {
            continue;
        }
        const char *model = configstrings[CS_MODELS + entity.modelindex].c_str();
        if (Q_stristr(model, "sniper") || Q_stristr(model, "springfield")) {
            return true;
        }
        if (!Q_stricmpn(model, "models/weapons/", 15)) {
            sawWeapon = true;
        }
    }
    return !sawWeapon && IsClient(client) && players[client].hasScopedGun;
}

// The player a shot goes nearest to on its way, or a little past its end for one
// it stops in. The dead count: the one it kills is already.
void DemoReader::SetHit(DemoShot& shot) const
{
    float  nearest = SHOT_HIT_ACROSS;
    vec3_t line;

    VectorSubtract(shot.end, shot.start, line);
    VectorCopy(shot.end, shot.point);

    const float across = Square(line[0]) + Square(line[1]);
    if (across < 1) {
        return;
    }

    last->ForEachPlayer(
        [&](const entityState_t& entity)
        {
            vec3_t from, point;

            VectorSubtract(entity.origin, shot.start, from);
            const float along = (from[0] * line[0] + from[1] * line[1]) / across;
            VectorMA(shot.start, along, line, point);
            const float distance = DistanceAcross(point, entity.origin);
            const float height   = point[2] - entity.origin[2];

            if (entity.number == shot.client || along < 0 || along > 1 + SHOT_HIT_ACROSS / VectorLength(line)
                || distance >= nearest || height < -SHOT_HIT_DOWN || height > SHOT_HIT_UP) {
                return;
            }
            nearest        = distance;
            shot.hitClient = entity.number;
            VectorSubtract(point, entity.origin, shot.hit);
            VectorCopy(point, shot.point);
        }
    );
}

// From the view of the snapshot when it's the shooter's, else from the way their
// body is turned
void DemoReader::SetAim(DemoShot& shot, int which, const Snapshot& snapshot) const
{
    const entityState_t *entity = snapshot.Player(shot.client);

    if (which == 2 && snapshot.time <= shot.time) {
        return;
    }
    if (entity && entity->eFlags & EF_DEAD) {
        return;
    }

    if (snapshot.shown == shot.client) {
        shot.aims[which][PITCH] = AngleNormalize180(snapshot.ps.viewangles[PITCH]);
        shot.aims[which][YAW]   = snapshot.ps.viewangles[YAW];
    } else if (entity) {
        if (entity->eFlags & EF_CLIMBWALL) {
            shot.aims[which][PITCH] = AngleNormalize180(entity->bone_angles[0][PITCH]) * 2.0f;
            shot.aims[which][YAW]   = entity->angles[YAW] + AngleNormalize180(entity->bone_angles[0][YAW]) * 2.0f;
        } else {
            for (int i = 0; i < BODY_BONES; i++) {
                shot.aims[which][PITCH] += AngleNormalize180(entity->bone_angles[i][PITCH]);
            }
            shot.aims[which][YAW] = entity->angles[YAW];
        }
    } else {
        return;
    }
    shot.aimTimes[which] = snapshot.time;
}

static bool IsShotBefore(const DemoShot& shot, int time)
{
    return shot.time < time;
}

// The fight a kill ends: the shots of the killer and the victim before it, and
// the killer's after it, each at most FIGHT_GAP from the next. With a rifle, only
// the shot before the one that kills, not each one missed.
static void SetFight(DemoKill& kill, const std::vector<DemoShot>& shots)
{
    const auto first    = std::lower_bound(shots.begin(), shots.end(), kill.time, IsShotBefore);
    const bool oneShot  = kill.weapon == DemoWeapon::Rifle || kill.weapon == DemoWeapon::Sniper;
    const int  killer   = kill.killer.client;
    const int  opponent = oneShot ? -1 : kill.victim.client;

    kill.fightStart = kill.time;
    kill.fightEnd   = kill.time;
    if (killer < 0) {
        return;
    }

    for (auto shot = first; shot != shots.begin() && (--shot)->time >= kill.fightStart - FIGHT_GAP;) {
        if (shot->client == killer || (opponent >= 0 && shot->client == opponent)) {
            kill.fightStart = shot->time;
            if (oneShot) {
                break;
            }
        }
    }
    for (auto shot = first; shot != shots.end() && shot->time <= kill.fightEnd + FIGHT_GAP; ++shot) {
        if (shot->client == killer) {
            kill.fightEnd = shot->time;
        }
    }
}

// The shot that made a kill is told with it, or right before: the last one
// through the victim. If the demo omitted the sniper's gun entity completely,
// a sniper kill still tells us the gun was scoped.
static void SetKillingShot(const DemoKill& kill, std::vector<DemoShot>& shots)
{
    auto shot = std::lower_bound(shots.begin(), shots.end(), kill.time + 51, IsShotBefore);

    while (shot != shots.begin() && (--shot)->time >= kill.time - 100) {
        if (shot->client == kill.killer.client && shot->hitClient >= 0 && shot->hitClient == kill.victim.client) {
            shot->killed = kill.victim.client;
            if (kill.weapon == DemoWeapon::Sniper && !shot->scopedGun) {
                shot->scopedGun = true;
                if (!shot->scopeTime && IsScoped(*shot)) {
                    shot->scopeTime = std::max(1, shot->time - SCOPE_LEAST);
                }
            }
            return;
        }
    }
}

DemoIndex DemoReader::Finish()
{
    if (clientNum >= 0) {
        next.valid = false;
        TellPending();
    }

    for (DemoKill& kill : index.kills) {
        SetFight(kill, index.shots);
        SetKillingShot(kill, index.shots);
    }
    index.duration = now;

    return std::move(index);
}

DemoIndex Demo_BuildIndex(const DemoRead& read)
{
    const auto        reader = std::make_unique<DemoReader>();
    std::vector<byte> data(MAX_MSGLEN);
    bool              broken = false;
    int               header[2]; // number and length

    // most demos end with a length of -1, some just stop
    while (!broken && read(header, sizeof(header)) == sizeof(header) && LittleLong(header[1]) != -1) {
        const int length = LittleLong(header[1]);
        msg_t     msg;

        MSG_Init(&msg, data.data(), data.size());
        msg.cursize = length;
        broken      = length < 0 || length > MAX_MSGLEN || read(data.data(), length) != length
              || !reader->ReadMessage(LittleLong(header[0]), &msg);
    }

    DemoIndex index = reader->Finish();
    index.truncated = broken;

    return index;
}
