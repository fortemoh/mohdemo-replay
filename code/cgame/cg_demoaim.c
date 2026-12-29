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

// cg_demoaim.c: where the crosshair was as a player shot, seen from their eyes in a demo
//
// And when a player the demo doesn't show had a scope on (CG_DemoScope).
//
// Their screen showed their aim, which the demo has 20 times a second, and the kick of their gun, which it
// doesn't: their game worked it out after each shot, and sent their eyes with it. Each shot went where the
// crosshair was, give or take what its gun scatters. So the shots of the demo, known ahead (cgi.DemoShots),
// tell the crosshair:
// - the kick is worked out again from the shots before, as the gun's file has it (its viewkick)
// - what's still between that and where a shot went is partly the gun's scatter, which wasn't on their screen, and
//   partly what the aim and the kick are wrong by. How much the gun scatters is in its file too, and the rest is
//   told apart by it: all of it for a scoped rifle, little for a submachine gun in a long burst
// - a demo has a gun fire a snapshot before the one that has the aim it fired with (SHOT_AHEAD)

#include "cg_local.h"
#include "cg_viewkick.h"
#include "../corepp/tiki.h"

// msec from when a shot's gun fires to its time
#define SHOT_AHEAD 50

// msec before a shot that the crosshair starts to go by it, and after it that it stops
#define SHOT_BEFORE 150
#define SHOT_AFTER  250

// msec after its time that the server had a shot's kick in the shooter's aim, there and back. With this and the aim
// of its own snapshot, 500 shots of 3 demos went as far from the crosshair as their guns scatter (half of the first
// 0.6 deg, of those in a burst 1.5), with others further
#define KICK_DELAY 50
// msec after a shot fires that its own recoil appears on screen (fixed, independent of export FPS)
#define KICK_SHOWN 1

// msec a scope stays on after its shot, the middle of 1,783 real ones, and is on before at most
#define SCOPE_AFTER  200
#define SCOPE_BEFORE 3000

// msec of shots before now that can still have an effect
#define SHOTS_PAST 2000
#define MAX_SHOTS  64

// what the aim and the kick are wrong by, deg: at least, and of the kick; with the middle of what's random in it
#define WRONG_LEAST 0.25f
#define WRONG_KICK  0.15f

// a shot this far from the aim is another player's, deg
#define SHOT_FAR 10

// a shot that ends this near tells nothing
#define SHOT_NEAR 64

// the speed a gun scatters most at (sv_runspeed)
#define RUN_SPEED 250.0f

typedef struct {
    dtiki_t   *tiki;
    vkParams_t kick;
    float      range;
    float      spread[2], spreadRun[2]; // across and up at that range, still and running
    float      spreadZoom;              // of it, still with the scope on
    float      burstAdd, burstFall, burstMost, burstTime; // what shots in a row add to it
} gun_t;

static struct {
    int            client;
    gun_t          gun;
    int            numShots;
    demoShotInfo_t shots[MAX_SHOTS];
} aim;

void CG_DemoAim_Init(void)
{
    memset(&aim, 0, sizeof(aim));
}

// where a shot went through its victim (or ended), both at shot time (optional) and where that victim is drawn now
static void CG_DemoShotTarget(const demoShotInfo_t *shot, vec3_t target, vec3_t drawn)
{
    const float *at = shot->hitClient >= 0 ? shot->point : shot->end;

    if (target) {
        VectorCopy(at, target);
    }
    VectorCopy(at, drawn);
    if (shot->hitClient >= 0 && shot->hitClient < MAX_CLIENTS && cg_entities[shot->hitClient].currentValid) {
        CG_CalcEntityLerpPositions(&cg_entities[shot->hitClient]);
        VectorAdd(cg_entities[shot->hitClient].lerpOrigin, shot->hit, drawn);
        if (Distance(drawn, at) > SHOT_NEAR) {
            VectorCopy(at, drawn);
        }
    }
}

/*
===============
CG_DemoGunCommand

A command of a gun's file, with at least numArgs of them, NULL if it has none
===============
*/
static const dtikicmd_t *CG_DemoGunCommand(const dtikicmd_t *cmds, int num, const char *name, int numArgs)
{
    int i;

    for (i = 0; i < num; i++) {
        if (cmds[i].num_args > numArgs && !Q_stricmp(cmds[i].args[0], name)) {
            return &cmds[i];
        }
    }
    return NULL;
}

// one of the server's: for multiplayer, else for both. arg from 1
static float CG_DemoGunValue(const dtiki_t *tiki, const char *name, int arg, float other)
{
    const dtikicmd_t *cmds = tiki->a->server_initcmds;
    const dtikicmd_t *cmd  = CG_DemoGunCommand(cmds, tiki->a->num_server_initcmds, va("dm%s", name), arg);

    if (!cmd) {
        cmd = CG_DemoGunCommand(cmds, tiki->a->num_server_initcmds, name, arg);
    }
    return cmd ? atof(cmd->args[arg]) : other;
}

/*
===============
CG_DemoScope

The zoom of the scope a player the demo doesn't show has on, 0 for none: from when the demo's index has it come on for
a shot, till a moment after, but not while they reload or change guns
===============
*/
float CG_DemoScope(const snapshot_t *snap, const entityState_t *pl)
{
    static const char *const busy[] = {"reload", "_raise", "_lower"};
    dtiki_t                 *body   = CG_FollowEyes_BodyTiki(pl);
    demoShotInfo_t           shots[8];
    dtiki_t                 *gun;
    int                      num, i, j;

    if (pl->eFlags & EF_DEAD) {
        return 0;
    }

    num = cgi.DemoShots(
        pl->number, snap->serverTime + SHOT_AHEAD - SCOPE_AFTER, snap->serverTime + SCOPE_BEFORE, shots, ARRAY_LEN(shots)
    );
    for (i = 0; i < num && (!shots[i].scopeTime || shots[i].scopeTime >= snap->serverTime); i++) {}
    if (i == num || !CG_FollowEyes_Weapon(snap, pl, &gun)) {
        return 0;
    }

    for (i = 0; body && i < MAX_FRAMEINFOS; i++) {
        const char *anim = pl->frameInfo[i].weight > 0.3f ? cgi.Anim_NameForNum(body, pl->frameInfo[i].index) : NULL;

        for (j = 0; anim && j < (int)ARRAY_LEN(busy); j++) {
            if (strstr(anim, busy[j])) {
                return 0;
            }
        }
    }
    return CG_DemoGunValue(gun, "zoom", 1, 0);
}

/*
===============
CG_DemoReadGun

What a gun's file has of its kick and scatter
===============
*/
static void CG_DemoReadGun(dtiki_t *tiki, gun_t *gun)
{
    const int         fire = cgi.Anim_NumForName(tiki, "fire");
    const dtikicmd_t *kick = NULL;
    int               i;

    memset(gun, 0, sizeof(*gun));
    gun->tiki = tiki;

    if (fire >= 0 && tiki->a->animdefs[fire]) {
        kick = CG_DemoGunCommand(
            tiki->a->animdefs[fire]->client_cmds, tiki->a->animdefs[fire]->num_client_cmds, "viewkick", 9
        );
    }
    if (kick) {
        for (i = 0; i < 2; i++) {
            gun->kick.min[i] = atof(kick->args[1 + i * 2]);
            gun->kick.max[i] = atof(kick->args[2 + i * 2]);
        }
        gun->kick.recenter        = atof(kick->args[5]);
        gun->kick.pattern         = kick->args[6][0];
        gun->kick.pitchMax        = atof(kick->args[7]);
        gun->kick.yawMax          = atof(kick->args[8]);
        gun->kick.scatterPitchMax = atof(kick->args[9]);
        gun->kick.minDecay        = kick->num_args > 10 ? atof(kick->args[10]) : 12;
        gun->kick.maxDecay        = kick->num_args > 11 ? atof(kick->args[11]) : 25;
    }

    gun->range = Q_max(1, CG_DemoGunValue(tiki, "bulletrange", 1, 4000));
    for (i = 0; i < 2; i++) {
        gun->spread[i]    = CG_DemoGunValue(tiki, "bulletspread", 1 + i, 0);
        gun->spreadRun[i] = CG_DemoGunValue(tiki, "bulletspread", 3 + i, gun->spread[i]);
    }
    gun->spreadZoom = CG_DemoGunValue(tiki, "zoomspreadmult", 1, 1);
    gun->burstAdd   = CG_DemoGunValue(tiki, "firespreadmult", 1, 0);
    gun->burstFall  = CG_DemoGunValue(tiki, "firespreadmult", 2, 0);
    gun->burstMost  = CG_DemoGunValue(tiki, "firespreadmult", 3, 0);
    gun->burstTime  = CG_DemoGunValue(tiki, "firespreadmult", 4, 0);
}

/*
===============
CG_DemoScatter

How far a shot goes from the crosshair, deg across and up, as Weapon::Shoot has it: two shots of three go nearer
===============
*/
static void CG_DemoScatter(int shot, float scatter[2])
{
    const gun_t *gun    = &aim.gun;
    const float  still  = 1 - Q_min(1, aim.shots[shot].speed / RUN_SPEED);
    const float  scoped = cg.snap->ps.stats[STAT_INZOOM] || aim.shots[shot].scopeTime;
    const float  zoomed = scoped ? 1 + still * (gun->spreadZoom - 1) : 1;
    float        burst  = 0;
    int          i;

    for (i = 1; i <= shot; i++) {
        const float gap = (aim.shots[i].time - aim.shots[i - 1].time) / 1000.0f;

        burst += gun->burstAdd;
        if (gun->burstMost > 0) {
            burst = Q_min(burst, gun->burstMost);
        }
        burst = gap <= gun->burstTime ? Q_max(0, burst - gap * gun->burstFall) : 0;
    }

    for (i = 0; i < 2; i++) {
        const float spread = gun->spread[i] * still + gun->spreadRun[i] * (1 - still);

        scatter[i] = RAD2DEG(atan(spread * (1 + burst) * zoomed / gun->range));
    }
}

/*
===============
CG_DemoKick

The kick on their screen at a time, of the shots before it, each shown this long after its own
===============
*/
static void CG_DemoKick(int time, int delay, float kick[2])
{
    int times[MAX_SHOTS], i;

    for (i = 0; i < aim.numShots; i++) {
        times[i] = aim.shots[i].time + delay;
    }
    CG_ViewKick_At(&aim.gun.kick, times, aim.numShots, time, kick);
}

/*
===============
CG_DemoAimAt

Their aim at a time, between those known before and after it: the snapshots', and around each shot
===============
*/
static void CG_DemoAimAt(int time, float sub, float angles[2])
{
    float from[2], to[2];
    int   fromTime = 0, toTime = 0, i, j;

    for (i = -2; i < aim.numShots * 3; i++) {
        const snapshot_t *snap = i == -2 ? cg.snap : cg.nextSnap;
        const float      *known;
        int               knownTime;

        if (i >= 0) {
            known     = aim.shots[i / 3].aims[i % 3];
            knownTime = aim.shots[i / 3].aimTimes[i % 3];
        } else if (snap && snap->ps.clientNum == aim.client) {
            known     = snap->ps.viewangles;
            knownTime = snap->serverTime;
        } else {
            continue;
        }

        if (knownTime && knownTime <= time && knownTime > fromTime) {
            fromTime = knownTime;
            from[0]  = known[0];
            from[1]  = known[1];
        }
        if (knownTime && knownTime >= time + (sub > 0 ? 1 : 0) && (!toTime || knownTime < toTime)) {
            toTime = knownTime;
            to[0]  = known[0];
            to[1]  = known[1];
        }
    }

    for (j = 0; j < 2; j++) {
        if (!fromTime || !toTime) {
            angles[j] = fromTime ? from[j] : toTime ? to[j] : cg.predicted_player_state.viewangles[j];
        } else {
            const float frac = toTime > fromTime ? ((float)(time - fromTime) + sub) / (toTime - fromTime) : 0;

            angles[j] = LerpAngle(from[j], to[j], frac);
        }
    }
}

/*
===============
CG_DemoShotAway

How far from their aim and the kick drawn the crosshair was at a shot
===============
*/
static void CG_DemoShotAway(int index, float away[2])
{
    const demoShotInfo_t *shot = &aim.shots[index];
    const playerState_t  *ps   = &cg.predicted_player_state;
    vec3_t                eye, dir, went, drawn, target;
    float                 at[2], kick[2], shown[2], scatter[2], left[2];
    int                   i;

    CG_DemoAimAt(shot->time, 0, at);
    CG_DemoKick(shot->time, KICK_DELAY, kick);
    CG_DemoKick(shot->time, KICK_SHOWN, shown);
    CG_DemoScatter(index, scatter);
    VectorSubtract(shot->end, shot->start, dir);
    vectoangles(dir, went);

    // from the camera, which the last frame had here, to what the shot went through, where that's drawn
    VectorMA(cg.playerHeadPos, cg.frametime / 1000.0f, ps->velocity, eye);
    if (Distance(eye, ps->origin) > 128) {
        VectorCopy(shot->start, eye);
    }
    CG_DemoShotTarget(shot, target, drawn);
    VectorSubtract(target, shot->start, target);
    VectorSubtract(drawn, eye, drawn);
    if (VectorLength(target) < SHOT_NEAR || VectorLength(drawn) < SHOT_NEAR) {
        VectorCopy(target, drawn);
    }
    vectoangles(target, target);
    vectoangles(drawn, drawn);

    for (i = 0; i < 2; i++) {
        left[i] = AngleSubtract(went[i], at[i] + kick[i] - ps->damage_angles[i]);
    }
    if (Square(left[0]) + Square(left[1]) > Square(SHOT_FAR)) {
        left[0] = left[1] = 0;
    }
    for (i = 0; i < 2; i++) {
        const float draw  = kick[0] ? (aim.gun.kick.max[i] - aim.gun.kick.min[i]) / sqrt(12) : 0;
        const float wrong = Square(WRONG_LEAST) + Square(WRONG_KICK * kick[i]) + Square(draw);

        // (the scatter is across, then up; the angles pitch, then yaw)
        away[i] = left[i] * wrong / (wrong + Square(scatter[!i])) + AngleSubtract(drawn[i], target[i]) + kick[i] - shown[i];
    }
}

/*
===============
CG_DemoAim

Makes the kick of this frame's view one that puts the crosshair where it was, when it's through a player's eyes and
they shoot about now
===============
*/
void CG_DemoAim(float kick[2])
{
    const playerState_t *ps = &cg.snap->ps;
    const entityState_t *pl = &cg_entities[ps->clientNum].currentState;
    dtiki_t             *tiki;
    float                angles[2], away[2], share, all = 0, sum[2] = {0, 0}, sub = 0;
    const float          renderFrac = cgi.GetRenderTimeFraction();
    int                  time = cg.time, last, i, j;

    if (!cg.demoPlayback || (ps->pm_flags & (PMF_CAMERA_VIEW | PMF_TURRET | PMF_INTERMISSION))
        || ps->stats[STAT_HEALTH] <= 0) {
        return;
    }

    if (cg.nextSnap && !cg.nextFrameTeleport) {
        float smooth[2];

        if (CG_DemoSmoothAngles(ps->clientNum, cg.snap->serverTime, cg.nextSnap->serverTime, cg.frameInterpolation, smooth)) {
            cg.predicted_player_state.viewangles[0] = cg.refdefViewAngles[0] = smooth[0];
            cg.predicted_player_state.viewangles[1] = cg.refdefViewAngles[1] = smooth[1];
        }
    }

    aim.client   = ps->clientNum;
    aim.numShots = cgi.DemoShots(
        aim.client, cg.time - SHOTS_PAST, cg.time + SHOT_AHEAD + SHOT_BEFORE, aim.shots, MAX_SHOTS
    );
    if (!aim.numShots || !CG_FollowEyes_Weapon(cg.snap, pl, &tiki)) {
        return;
    }
    if (tiki != aim.gun.tiki) {
        CG_DemoReadGun(tiki, &aim.gun);
    }

    // the last shot whose gun has fired, and the next
    for (last = -1; last + 1 < aim.numShots && aim.shots[last + 1].time - SHOT_AHEAD <= cg.time; last++) {}

    {
        const int gap = last >= 0 && last + 1 < aim.numShots ? aim.shots[last + 1].time - aim.shots[last].time : INT_MAX;

        for (i = Q_max(0, last); i <= last + 1 && i < aim.numShots; i++) {
            const float since = (float)(cg.time - (aim.shots[i].time - SHOT_AHEAD)) + renderFrac;

            share = 1 - (since < 0 ? -since / Q_min(gap, SHOT_BEFORE) : since / Q_min(gap, SHOT_AFTER));
            if (share <= 0) {
                continue;
            }
            share = share * share * (3 - 2 * share);
            all += share;
            CG_DemoShotAway(i, away);
            for (j = 0; j < 2; j++) {
                sum[j] += share * away[j];
            }
        }
        {
            const float offset = SHOT_AHEAD * Q_min(1.0f, all) + renderFrac;
            const int   whole  = (int)floorf(offset);

            time += whole;
            sub = offset - whole;
        }
    }

    CG_DemoAimAt(time, sub, angles);
    CG_DemoKick(time, KICK_SHOWN, kick);
    {
        const float blend = Q_min(1.0f, all);

        for (j = 0; j < 2; j++) {
            kick[j] += sum[j] + blend * AngleSubtract(angles[j], cg.predicted_player_state.viewangles[j]);
        }
    }
}

/*
===============
CG_DemoAim_Behind

Eases a zoomed camera behind an unshown sniper onto where their scoped shot went, so the target stays centered at 4x
zoom instead of drifting with quantized bone angles
===============
*/
void CG_DemoAim_Behind(int client, const vec3_t eye, vec3_t angles)
{
    const float    now = (float)cg.time + cgi.GetRenderTimeFraction();
    demoShotInfo_t shots[8];
    int            num, i, j;

    if (client < 0 || client >= MAX_CLIENTS) {
        return;
    }
    num = cgi.DemoShots(
        client, cg.time + SHOT_AHEAD - SHOT_AFTER, cg.time + SCOPE_BEFORE, shots, ARRAY_LEN(shots)
    );
    for (i = 0; i < num; i++) {
        const demoShotInfo_t *shot = &shots[i];
        vec3_t                target, dir, went;
        float                 fireAt, frac;

        if (!shot->scopeTime || shot->scopeTime > cg.time) {
            continue;
        }
        CG_DemoShotTarget(shot, NULL, target);
        VectorSubtract(target, eye, dir);
        if (VectorLength(dir) < SHOT_NEAR) {
            return;
        }
        vectoangles(dir, went);
        if (Square(AngleSubtract(went[0], angles[0])) + Square(AngleSubtract(went[1], angles[1])) > Square(SHOT_FAR)) {
            return;
        }

        fireAt = (float)(shot->time - SHOT_AHEAD);
        if (now <= fireAt) {
            frac = (now - shot->scopeTime) / Q_max(1.0f, fireAt - shot->scopeTime);
        } else if (now <= fireAt + SCOPE_AFTER) {
            frac = 1.0f;
        } else {
            frac = 1.0f - (now - (fireAt + SCOPE_AFTER)) / (SHOT_AFTER - SCOPE_AFTER);
        }
        frac = Q_clamp_float(frac, 0, 1);
        frac = frac * frac * (3 - 2 * frac);
        for (j = 0; j < 2; j++) {
            angles[j] += frac * AngleSubtract(went[j], angles[j]);
        }
        return;
    }
}
