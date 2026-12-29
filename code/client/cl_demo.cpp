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

// cl_demo.cpp: playing demos: seeking, pausing, rounds, a list of clips, the
// state file for whoever controls the game
//
// A demo only plays forward: going back starts it again, and reading ahead to
// a time isn't drawn. For cgame that's a jump in time (demoView_t.jumps).
// Demo times are msec from the demo's first snapshot, as in its index.

#include "client.h"
#include "cl_censor.h"
#include "cl_demo.h"
#include "cl_ui.h"
#include "cl_uiextras.h"
#include "cl_video.h"
#include "omaha/snd_renderer.h"
#include "../qcommon/bg_compat.h"
#include "../demo/demo_index.h"
#include "../demo/demo_json.h"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <sstream>

// who is filmed when a clip doesn't say: "recorded" (as the demo has it), "behind" or "eyes"
static cvar_t *cl_demoRecorderView; // while the recorder plays
static cvar_t *cl_demoFollowedView; // while they spectate someone

static cvar_t *cl_censor; // the words starred out of names and messages, separated by spaces or commas

struct ListedClip {
    int            start  = 0;
    int            end    = 0;
    demoViewType_t view   = DEMOVIEW_RECORDED;
    int            client = -1; // whoever the demo shows
    int            number = 0;
};

static struct {
    std::string             name; // as given to the demo command
    std::string             path;
    DemoIndex               index;
    int                     startTime; // server time of the first snapshot, 0 when not read yet
    int                     seek = -1; // the time sought, -1 for none
    bool                    landed;    // on it, in the last frame
    int                     jumps;
    bool                    paused;
    bool                    over;      // it has played, or its last clip
    std::vector<ListedClip> clips;     // in order
    bool                    clipsOnly; // or all of the demo plays
    size_t                  clip;      // the last one that began
    int                     gunTimes[PACKET_BACKUP]; // when the view model's animation of each snapshot kept began
    int                     ack;
    std::string             error;
} demo;

static void CL_DemoFail(const std::string& error)
{
    demo.error = error;
    Com_Printf(S_COLOR_RED "%s\n", error.c_str());
}

static bool CL_DemoPlaying(void)
{
    if (!clc.demoplaying) {
        Com_Printf("Not playing a demo.\n");
    }
    return clc.demoplaying;
}

static void CL_DemoStopVideo(void)
{
    const std::string error = CL_VideoStop();

    if (!error.empty()) {
        CL_DemoFail(error);
    }
}

/*
====================
CL_DemoRestart

Plays the demo from its first message
====================
*/
static void CL_DemoRestart(void)
{
    // make sure a local server is killed
    // 2 means don't force disconnect of local client
    Cvar_Set("sv_killserver", "2");

    clc.demoplaying = qfalse; // it goes on: nothing to do about its end
    CL_Disconnect();
    CL_FlushMemory(); // as CL_Connect

    FS_FOpenFileRead(demo.path.c_str(), &clc.demofile, qtrue, qtrue);
    Q_strncpyz(clc.demoName, demo.name.c_str(), sizeof(clc.demoName));
    Q_strncpyz(clc.servername, demo.name.c_str(), sizeof(clc.servername));
    demo.startTime = 0;
    demo.jumps++;

    UI_CloseConsole();
    clc.state       = CA_CONNECTED;
    clc.demoplaying = qtrue;

    // read demo messages until connected
    while (clc.state >= CA_CONNECTED && clc.state < CA_PRIMED) {
        CL_ReadDemoMessage();
    }
    // don't get the first snapshot this frame, to prevent the long
    // time from the gamestate load from messing causing a time skip
    clc.firstDemoFrameSkipped = qfalse;
}

/*
====================
CL_DemoJump

To a time of the demo: read ahead to in the next frames (CL_DemoSeek)
====================
*/
static void CL_DemoJump(int time)
{
    demo.over = false;
    demo.seek = std::clamp(time, 0, std::max(demo.index.duration - 1, 0));
    if (clc.state == CA_ACTIVE && demo.startTime + demo.seek < cl.serverTime) {
        CL_DemoRestart();
    }
}

bool CL_DemoSeeking(void)
{
    return clc.demoplaying && demo.seek >= 0;
}

static int CL_DemoTime(void)
{
    if (demo.seek >= 0) {
        return demo.seek;
    }
    return clc.state == CA_ACTIVE ? cl.serverTime - demo.startTime : 0;
}

/*
====================
CL_DemoSeek

Reads ahead to the time sought without drawing what's between. Cgame has to run
the server's commands, of which only so many are kept: with more of them it gets
a frame to do so, and the next one reads on. Returns the server time to draw, or
-1 when there's nothing to draw yet
====================
*/
static int CL_DemoSeek(void)
{
    const int target       = std::max(demo.startTime + demo.seek, cl.serverTime);
    const int firstCommand = clc.serverCommandSequence;
    int       time;

    S_Omaha_HoldMix(qtrue);
    while (cl.snap.serverTime <= target && clc.serverCommandSequence - firstCommand < MAX_RELIABLE_COMMANDS / 2) {
        CL_ReadDemoMessage();
        if (clc.state != CA_ACTIVE) {
            return -1; // another level, or the end
        }
    }

    time = target;
    if (cl.snap.serverTime > target) {
        demo.seek   = -1;
        demo.landed = true;
    } else {
        time = cl.snap.serverTime;
    }

    // a frame long enough for what cgame smooths over time to settle
    cl.oldServerTime = std::max(time - 1000, cl.serverStartTime);
    demo.jumps++;
    S_StopAllSounds(qfalse);
    UI_ClearState();
    return time;
}

/*
====================
CL_DemoPlayOn

Reads what the frame at a server time needs. A clip ends before the first frame
that needs a snapshot from its end on: that one can be of another round, with the
scores up, or of another player. Returns the server time to draw, or -1 when
there's nothing to
====================
*/
static int CL_DemoPlayOn(int time)
{
    while (cl.snap.serverTime <= time) {
        CL_ReadDemoMessage();
        if (clc.state != CA_ACTIVE) {
            return -1;
        }
    }
    if (!demo.clipsOnly) {
        while (demo.clip + 1 < demo.clips.size() && demo.clips[demo.clip + 1].start <= time - demo.startTime) {
            demo.clip++;
        }
        return time;
    }

    const int  end  = demo.startTime + demo.clips[demo.clip].end;
    const bool last = demo.clip + 1 == demo.clips.size();

    if (!last && demo.clips[demo.clip + 1].start == demo.clips[demo.clip].end) {
        // the next goes on from it
        if (time >= end) {
            demo.clip++;
        }
        return time;
    }
    if (cl.snap.serverTime < end) {
        return time;
    }

    if (last) {
        demo.paused = true;
        demo.over   = true;
        CL_DemoStopVideo();
    } else {
        demo.clip++;
        CL_DemoJump(demo.clips[demo.clip].start);
    }
    return cl.serverTime;
}

/*
====================
CL_DemoAdvance

Where the demo is in a frame that lasts msec
====================
*/
static int CL_DemoAdvance(int msec)
{
    const bool recording = CL_VideoFile()[0] != 0;
    int        time      = cl.serverTime;

    // a slow frame doesn't skip a part of the demo
    msec = recording ? CL_VideoFrameMsec() : std::min(msec, 100);
    if (demo.landed) {
        // cgame ran the commands of the time gone over as it drew the last frame: the HUD, drawn before, has them now
        demo.landed = false;
    } else if (demo.seek < 0 && !demo.paused) {
        time = CL_DemoPlayOn(time + msec);
    }
    if (demo.seek >= 0 && clc.state == CA_ACTIVE) {
        time = CL_DemoSeek();
    }
    if (time < 0 || clc.state != CA_ACTIVE) {
        return msec;
    }

    // CL_ServerTimeNow makes the same of it, once this frame's time is added
    cl.serverTime      = time;
    cl.serverTimeDelta = time - cls.realtime - msec + (int)Com_Clamp(-30, 30, cl_timeNudge->integer);
    if (recording && demo.seek < 0 && !demo.landed && !demo.paused) {
        CL_VideoTakeFrame();
    }
    return msec;
}

/*
====================
CL_DemoWriteState

demostate.json, for whoever controls the game through com_pipefile: when anything
changes, but ten times a second at most when it's only the time or the frames
====================
*/
static void CL_DemoWriteState(void)
{
    static std::string written, writtenRest;
    static int         writtenAt;
    const bool         playing = clc.demoplaying;
    const int          time    = playing ? CL_DemoTime() : 0;
    const bool         clip    = playing && !demo.clips.empty() && time >= demo.clips[demo.clip].start;
    JsonObject         state;

    state.Number("ack", demo.ack)
        .Path("demo", playing ? demo.name : "")
        .Number("duration", playing ? demo.index.duration : 0)
        .Flag("paused", playing && demo.paused)
        .Flag("seeking", CL_DemoSeeking())
        .Number("clip", clip ? demo.clip + 1 : 0)
        .Flag("over", demo.over)
        .Path("recording", CL_VideoFile())
        .Path("error", demo.error);

    const std::string rest = state.End();
    const std::string text = state.Number("time", time).Number("frames", CL_VideoFrames()).End();

    if (text == written || (rest == writtenRest && Sys_Milliseconds() - writtenAt < 100)) {
        return;
    }

    const std::string path = FS_BuildOSPath(Cvar_VariableString("fs_homedatapath"), "", "demostate.json");
    std::error_code   failed;

    {
        std::ofstream out(path + ".tmp", std::ios::binary);
        out << text << "\n";
    }
    std::filesystem::rename(path + ".tmp", path, failed);
    if (failed) {
        return; // retry next frame if the reader has demostate.json open on Windows
    }
    written     = text;
    writtenRest = rest;
    writtenAt   = Sys_Milliseconds();
}

int CL_DemoFrame(int msec)
{
    if (clc.demoplaying) {
        clc.lastPacketTime = cls.realtime; // a paused demo doesn't time out
        if (CL_VideoFailed()) {
            CL_DemoStopVideo();
        }
        if (clc.state == CA_ACTIVE) {
            msec = CL_DemoAdvance(msec);
        }
    }
    S_Omaha_HoldMix(clc.demoplaying && (demo.paused || demo.seek >= 0 || CL_VideoFile()[0]) ? qtrue : qfalse);
    if (Cvar_VariableString("com_pipefile")[0]) {
        CL_DemoWriteState();
    }
    return msec;
}

void CL_DemoMessage(void)
{
    static playerState_t last; // when its view model's animation began
    static int           time;
    const playerState_t& ps = cl.snap.ps;

    if (!cl.snap.valid || (cl.snap.snapFlags & SNAPFLAG_NOT_ACTIVE)) {
        return;
    }
    if (!demo.startTime || ps.iViewModelAnim != last.iViewModelAnim
        || ps.iViewModelAnimChanged != last.iViewModelAnimChanged || ps.clientNum != last.clientNum) {
        time = cl.snap.serverTime;
    }
    if (!demo.startTime) {
        demo.startTime = cl.snap.serverTime;
    }
    last = ps;

    demo.gunTimes[cl.snap.messageNum & PACKET_MASK] = time;
}

void CL_DemoStopped(void)
{
    if (!clc.demoplaying) {
        return;
    }
    CL_DemoStopVideo();
    if (com_errorEntered) {
        CL_DemoFail(Cvar_VariableString("com_errorMessage"));
    } else if (!demo.startTime) {
        CL_DemoFail("There's nothing to play in " + demo.path);
    }
    demo.over = true;
}

void CL_DemoClearState(void)
{
    static clientActive_t before; // too big for the stack

    // the next snapshots can be deltas of the level before's
    before = cl;
    CL_ClearState();
    memcpy(cl.snapshots, before.snapshots, sizeof(cl.snapshots));
    memcpy(cl.parseEntities, before.parseEntities, sizeof(cl.parseEntities));
    cl.parseEntitiesNum = before.parseEntitiesNum;
    cl.snap.messageNum  = before.snap.messageNum;
}

void CL_DemoDrawNumber(void)
{
    const int number = clc.demoplaying && demo.clipsOnly ? demo.clips[demo.clip].number : 0;

    if (!number || clc.state != CA_ACTIVE || CL_DemoSeeking()) {
        return;
    }

    static UIFont font("facfont-20");
    const float   scale[2] = {uid.scaleRes[0] * 2, uid.scaleRes[1] * 2}; // twice the HUD's
    // between the health and the ammo, over what the HUD has there
    const float bottom = std::min(uid.vidHeight - 44 * uid.scaleRes[1], UI_Extras_BottomFree());

    re.Set2DWindow(0, 0, uid.vidWidth, uid.vidHeight, 0, uid.vidWidth, uid.vidHeight, 0, -1, 1);
    re.Scissor(0, 0, uid.vidWidth, uid.vidHeight);
    font.setColor(UWhite);
    font.PrintOutlinedJustified(
        UIRect2D(0, 0, uid.vidWidth, bottom), FONT_JUSTHORZ_CENTER, FONT_JUSTVERT_BOTTOM, va("#%d", number), UBlack, scale
    );
}

// the name in a player's configstring, up to its end or a quote's
static void CL_DemoCensorName(char *info)
{
    if (char *name = strstr(info, "name\\")) {
        name += strlen("name\\");
        CL_Censor(name, strcspn(name, "\\\""), cl_censor->string);
    }
}

void CL_DemoCensorCommand(char *command)
{
    int number;

    if (!clc.demoplaying || !cl_censor->string[0]) {
        return;
    }
    if (sscanf(command, "cs %d", &number) == 1) {
        number = CPT_NormalizeConfigstring(number);
        if (number >= CS_PLAYERS && number < CS_PLAYERS + MAX_CLIENTS) {
            CL_DemoCensorName(command);
        }
        return;
    }
    for (const char *shown : {"print ", "hudprint ", "printdeathmsg "}) {
        if (!strncmp(command, shown, strlen(shown))) {
            char *text = command + strlen(shown);

            CL_Censor(text, strlen(text), cl_censor->string);
        }
    }
}

void CL_DemoCensorNames(void)
{
    if (!clc.demoplaying || !cl_censor->string[0]) {
        return;
    }
    for (int i = CS_PLAYERS; i < CS_PLAYERS + MAX_CLIENTS; i++) {
        CL_DemoCensorName(cl.gameState.stringData + cl.gameState.stringOffsets[i]);
    }
}

// in the middle of the screen, a demo shows only the round results ("Axis win!", in the languages seen),
// not welcomes, ads, "Press fire to join the battle!" or warnings to the recorder, and none a seek went over
bool CL_DemoHidesCenterPrint(const char *text)
{
    static const char *const results[] = {"win!", "draw!", "gewinnen!", "Unentschieden!", "l'emporte", "Match nul"};

    if (!clc.demoplaying) {
        return false;
    }
    if (CL_DemoSeeking() || !text) {
        return true;
    }
    for (const char *result : results) {
        if (Q_stristr(text, result)) {
            return false;
        }
    }
    return true;
}

// whether a player has died since the current round began, by the demo's index:
// a jump into a round skips the death messages that happened before it
bool CL_DemoDeadThisRound(int client)
{
    if (!clc.demoplaying || !demo.startTime || client < 0 || client >= MAX_CLIENTS) {
        return false;
    }

    const int now = cl.snap.valid ? cl.snap.serverTime - demo.startTime : CL_DemoTime();
    int       start = 0;

    for (const DemoRound& round : demo.index.rounds) {
        if (round.start <= now) {
            start = round.start;
        } else {
            break;
        }
    }

    auto kill = std::lower_bound(
        demo.index.kills.begin(), demo.index.kills.end(), start, [](const DemoKill& k, int time) { return k.time < time; }
    );
    for (; kill != demo.index.kills.end() && kill->time <= now; ++kill) {
        if (kill->victim.client == client) {
            return true;
        }
    }
    return false;
}

static bool CL_DemoReadView(const std::string& name, demoViewType_t *view)
{
    if (name == "behind") {
        *view = DEMOVIEW_BEHIND;
    } else if (name == "eyes") {
        *view = DEMOVIEW_EYES;
    } else {
        *view = DEMOVIEW_RECORDED;
        return name == "recorded";
    }
    return true;
}

// the player a snapshot shows, whom the recorder follows when it isn't them, or -1
static int CL_DemoShown(const playerState_t& ps)
{
    if (ps.clientNum != clc.clientNum || !(ps.pm_flags & PMF_SPECTATING)) {
        return ps.clientNum;
    }
    return ps.pm_flags & PMF_CAMERA_VIEW ? ps.stats[STAT_INFOCLIENT] : -1;
}

void CL_DemoView(int serverTime, demoView_t *view)
{
    size_t i = demo.clip;

    *view = {DEMOVIEW_RECORDED, -1, demo.jumps, serverTime};
    for (int number = cl.snap.messageNum; number > cl.snap.messageNum - PACKET_BACKUP; number--) {
        const clSnapshot_t& snap = cl.snapshots[number & PACKET_MASK];

        if (snap.valid && snap.messageNum == number && snap.serverTime <= serverTime) {
            view->gunTime = demo.gunTimes[number & PACKET_MASK];
            view->client  = CL_DemoShown(snap.ps);
            break;
        }
    }
    if (view->client >= 0) {
        CL_DemoReadView(
            (view->client == clc.clientNum ? cl_demoRecorderView : cl_demoFollowedView)->string, &view->type
        );
    }
    if (!demo.clipsOnly) {
        return;
    }
    // past the end of a clip that the next goes on from, it's the next's
    while (i + 1 < demo.clips.size() && demo.clips[i + 1].start == demo.clips[i].end
           && serverTime - demo.startTime >= demo.clips[i].end) {
        i++;
    }
    if (demo.clips[i].client >= 0) {
        view->type   = demo.clips[i].view;
        view->client = demo.clips[i].client;
    }
}

void CL_DemoBaseline(int number, entityState_t *state)
{
    *state = cl.entityBaselines[number];
}

int CL_DemoShots(int client, int startTime, int endTime, demoShotInfo_t *shots, int maxShots)
{
    const std::vector<DemoShot>& all = demo.index.shots;
    int                          num = 0;

    startTime -= demo.startTime;
    endTime -= demo.startTime;

    auto shot = std::lower_bound(all.begin(), all.end(), startTime, [](const DemoShot& s, int time) {
        return s.time < time;
    });
    for (; shot != all.end() && shot->time <= endTime && num < maxShots; ++shot) {
        if (shot->client != client) {
            continue;
        }

        demoShotInfo_t& info = shots[num++];

        info.time      = shot->time + demo.startTime;
        info.hitClient = shot->hitClient;
        info.killed    = shot->killed;
        info.speed     = shot->speed;
        info.scopeTime = shot->scopeTime ? shot->scopeTime + demo.startTime : 0;
        VectorCopy(shot->start, info.start);
        VectorCopy(shot->end, info.end);
        VectorCopy(shot->hit, info.hit);
        VectorCopy(shot->point, info.point);
        memcpy(info.aims, shot->aims, sizeof(info.aims));
        for (int i = 0; i < 3; i++) {
            info.aimTimes[i] = shot->aimTimes[i] ? shot->aimTimes[i] + demo.startTime : 0;
        }
    }
    return num;
}

/*
====================
CL_DemoOpen

Finds a demo in demos/ and reads its index
====================
*/
static bool CL_DemoOpen(const char *name)
{
    for (const char *ext : {".dm3", (const char *)va(".dm_%d", com_protocol->integer)}) {
        const std::string path = std::string("demos/") + name + (COM_CompareExtension(name, ext) ? "" : ext);
        fileHandle_t      file;

        FS_FOpenFileRead(path.c_str(), &file, qtrue, qtrue);
        if (file) {
            CL_DemoStopVideo();
            demo.name  = name;
            demo.path  = path;
            demo.index = Demo_BuildIndex([file](void *buffer, int len) { return (int)FS_Read(buffer, len, file); });
            demo.clips.clear();
            demo.clipsOnly = false;
            demo.clip      = 0;
            demo.seek      = -1;
            demo.landed    = false;
            demo.paused    = false;
            demo.over      = false;
            FS_FCloseFile(file);
            return true;
        }
    }
    CL_DemoFail(std::string("There's no demo ") + name);
    return false;
}

static void CL_Demo_f(void)
{
    if (Cmd_Argc() != 2) {
        Com_Printf("demo <name>: plays a demo of the demos folder\n");
        return;
    }
    demo.error.clear();
    if (CL_DemoOpen(Cmd_Argv(1))) {
        CL_DemoRestart();
    }
}

// a time the user goes to: when only clips play, in the first one that isn't over then
static void CL_DemoGo(int time)
{
    demo.clip = 0;
    while (demo.clip + 1 < demo.clips.size()
           && (demo.clipsOnly ? demo.clips[demo.clip].end : demo.clips[demo.clip + 1].start) <= time) {
        demo.clip++;
    }
    CL_DemoJump(demo.clipsOnly ? std::max(time, demo.clips[demo.clip].start) : time);
}

// seconds, or minutes:seconds
static bool CL_DemoReadTime(const char *text, int *msec)
{
    double minutes = 0, seconds;
    char   more;

    if (sscanf(text, "%lf:%lf%c", &minutes, &seconds, &more) != 2) {
        minutes = 0;
        if (sscanf(text, "%lf%c", &seconds, &more) != 1) {
            return false;
        }
    }
    *msec = (int)lrint((minutes * 60 + seconds) * 1000);
    return true;
}

static void CL_DemoSeek_f(void)
{
    int time;

    if (!CL_DemoReadTime(Cmd_Argv(1), &time)) {
        Com_Printf("demoseek <seconds or minutes:seconds>: goes to a time of the demo\n");
    } else if (CL_DemoPlaying()) {
        CL_DemoGo(time);
    }
}

static void CL_DemoSkip_f(void)
{
    int time;

    if (!CL_DemoReadTime(Cmd_Argv(1), &time)) {
        Com_Printf("demoskip <seconds>: goes forward, or back when it's negative\n");
    } else if (CL_DemoPlaying()) {
        CL_DemoGo(CL_DemoTime() + time);
    }
}

static void CL_DemoPause_f(void)
{
    if (CL_DemoPlaying()) {
        demo.paused = !demo.paused;
    }
}

// 1 for next, -1 for prev, 0 for anything else
static int CL_DemoWay(void)
{
    const char *way = Cmd_Argv(1);

    if (Q_stricmp(way, "next") && Q_stricmp(way, "prev")) {
        Com_Printf("%s next|prev\n", Cmd_Argv(0));
        return 0;
    }
    return Q_stricmp(way, "next") ? -1 : 1;
}

// to the start of the next round or level, or of the last one that began over 3 seconds ago
static void CL_DemoRound_f(void)
{
    const int way = CL_DemoWay();

    if (!way || !CL_DemoPlaying()) {
        return;
    }

    const int  time = CL_DemoTime();
    int        to   = way > 0 ? INT_MAX : 0;
    const auto look = [&](int start) {
        if (way > 0 && start > time) {
            to = std::min(to, start);
        } else if (way < 0 && start < time - 3000) {
            to = std::max(to, start);
        }
    };

    for (const DemoRound& round : demo.index.rounds) {
        look(round.start);
    }
    for (const DemoLevel& level : demo.index.levels) {
        look(level.time);
    }
    if (to == INT_MAX) {
        Com_Printf("There's no next round.\n");
    } else {
        CL_DemoGo(to);
    }
}

static bool CL_DemoReadClip(const std::string& line, ListedClip& clip)
{
    std::istringstream in(line);
    std::string        view;

    return in >> clip.start >> clip.end >> view >> clip.client >> clip.number && clip.start < clip.end
        && clip.client < MAX_CLIENTS && CL_DemoReadView(view, &clip.view);
}

static bool CL_DemoReadClips(const char *name)
{
    char *text;

    if (FS_ReadFile(name, (void **)&text) < 0) {
        CL_DemoFail(std::string("There's no list of clips ") + name);
        return false;
    }

    std::istringstream      in(text);
    std::string             line;
    std::vector<ListedClip> clips;
    bool                    good = true;

    FS_FreeFile(text);
    while (good && std::getline(in, line)) {
        good = CL_DemoReadClip(line, clips.emplace_back());
    }
    if (!good) {
        CL_DemoFail(std::string(name) + " has a line that isn't a clip: " + line);
        return false;
    }
    demo.clips = std::move(clips);
    demo.clip  = 0;
    return true;
}

static void CL_DemoClips_f(void)
{
    const bool all = !Q_stricmp(Cmd_Argv(2), "all");

    if (Cmd_Argc() != (all ? 3 : 2)) {
        Com_Printf("democlips <file> [all]: plays only the clips a file lists, or all of the demo\n");
        return;
    }
    if (!CL_DemoPlaying() || !CL_DemoReadClips(Cmd_Argv(1))) {
        return;
    }
    demo.clipsOnly = !all && !demo.clips.empty();
    demo.paused    = false;
    demo.over      = false;
    if (demo.clipsOnly) {
        CL_DemoGo(0);
    }
}

// to the start of the next clip, or of the last one that began over a second ago
static void CL_DemoClip_f(void)
{
    const int way  = CL_DemoWay();
    const int time = CL_DemoTime();
    int       to   = way > 0 ? -1 : 0;

    if (!way || !CL_DemoPlaying() || demo.clips.empty()) {
        return;
    }
    for (int i = 0; i < (int)demo.clips.size(); i++) {
        const int start = demo.clips[i].start;

        if (way > 0 ? to < 0 && start > time : start < time - 1000) {
            to = i;
        }
    }
    if (to >= 0) {
        demo.paused = false;
        CL_DemoGo(demo.clips[to].start);
    }
}

static void CL_DemoVideo_f(void)
{
    if (Cmd_Argc() != 2) {
        Com_Printf("demovideo <name>: records what plays into videos/<name>.mp4, until stopvideo or its end\n");
        return;
    }
    if (!CL_DemoPlaying()) {
        return;
    }
    demo.error = CL_VideoStart(Cmd_Argv(1));
    if (!demo.error.empty()) {
        CL_DemoFail(demo.error);
    }
}

static void CL_DemoAck_f(void)
{
    demo.ack = atoi(Cmd_Argv(1));
}

static const struct {
    const char *name;
    xcommand_t  function;
} cl_demoCommands[] = {
    {"demo",      CL_Demo_f       },
    {"demoseek",  CL_DemoSeek_f   },
    {"demoskip",  CL_DemoSkip_f   },
    {"demopause", CL_DemoPause_f  },
    {"demoround", CL_DemoRound_f  },
    {"democlips", CL_DemoClips_f  },
    {"democlip",  CL_DemoClip_f   },
    {"demovideo", CL_DemoVideo_f  },
    {"stopvideo", CL_DemoStopVideo},
    {"demoack",   CL_DemoAck_f    },
};

void CL_DemoInit(void)
{
    for (const auto& command : cl_demoCommands) {
        Cmd_AddCommand(command.name, command.function);
    }
    cl_demoRecorderView = Cvar_Get("cl_demoRecorderView", "recorded", CVAR_ARCHIVE);
    cl_demoFollowedView = Cvar_Get("cl_demoFollowedView", "recorded", CVAR_ARCHIVE);
    cl_censor           = Cvar_Get("cl_censor", "", 0);
    CL_VideoInit();
}

void CL_DemoShutdown(void)
{
    for (const auto& command : cl_demoCommands) {
        Cmd_RemoveCommand(command.name);
    }
}
