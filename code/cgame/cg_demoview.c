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

// cg_demoview.c: whom a demo shows, and from where (cgi.DemoView)
//
// A snapshot that isn't shown as recorded is rewritten as it's read, into what a server sends someone who
// follows the player shown: their own playerstate when the demo has it, else one made from their entity.
// What there is for a player followed then does the rest: cg_followeyes.c shows them from their eyes. From
// behind, the camera is made here, and the playerstate has no one's number, so that every player, the
// recorder too, is drawn and heard as another.

#include "cg_local.h"
#include "../fgame/bg_local.h"

#define FOLLOWING (PMF_SPECTATING | PMF_CAMERA_VIEW)

// the camera behind a player, from their eyes: a stock server's (its g_spectatefollow_ settings)
#define BEHIND_FORWARD -56
#define BEHIND_UP      24
#define BEHIND_PITCH   2
#define BEHIND_LEAN    0.65f

// the player whose playerstate was made last from their entity, as it had them
static struct {
    int    client;
    int    serverTime;
    vec3_t origin;
    float  pitch; // while they lived
} made;

/*
===============
CG_DemoTakesOff

Whether a player begins a jump: the server has their eyes lower then
===============
*/
static qboolean CG_DemoTakesOff(const entityState_t *pl)
{
    dtiki_t *tiki = cgi.R_Model_GetHandle(cgs.model_draw[pl->modelindex]);
    int      i;

    for (i = 0; tiki && i < MAX_FRAMEINFOS; i++) {
        const char *anim = pl->frameInfo[i].weight > 0.3f ? cgi.Anim_NameForNum(tiki, pl->frameInfo[i].index) : NULL;

        if (anim && strstr(anim, "_takeoff")) {
            return qtrue;
        }
    }
    return qfalse;
}

/*
===============
CG_DemoViewAngles

Where a player looks, from how their body is turned (PmoveAdjustAngleSettings): it faces the way they look, and
the bones share the pitch; on a ladder their head turns by half of what they look away from it, on a turret by
all of it, and nothing else does. Dead, their bones are at rest
===============
*/
static void CG_DemoViewAngles(const entityState_t *pl, vec3_t angles)
{
    const float headShare = pl->eFlags & EF_CLIMBWALL ? 0.5f : CG_FollowEyes_OnTurret(pl) ? 1 : 0;
    int         i;

    VectorSet(angles, 0, pl->angles[YAW], 0);
    if (pl->eFlags & EF_DEAD) {
        angles[PITCH] = made.pitch;
    } else if (headShare) {
        angles[PITCH] = AngleNormalize180(pl->bone_angles[HEAD_TAG][PITCH]) / headShare;
        angles[YAW] += AngleNormalize180(pl->bone_angles[HEAD_TAG][YAW]) / headShare;
    } else {
        for (i = HEAD_TAG; i <= PELVIS_TAG; i++) {
            angles[PITCH] += AngleNormalize180(pl->bone_angles[i][PITCH]);
        }
    }
}

/*
===============
CG_DemoMakePlayerState

Makes ps that of a player the demo only has the entity of. What the game shows of the match stays the recorder's
===============
*/
static void CG_DemoMakePlayerState(playerState_t *ps, const entityState_t *pl, int serverTime)
{
    const int msec = serverTime - made.serverTime;
    vec3_t    mins, maxs;

    if (pl->number != made.client || msec <= 0 || msec > 1000) {
        memset(&made, 0, sizeof(made));
        VectorCopy(pl->origin, made.origin);
    }

    VectorSubtract(pl->origin, made.origin, ps->velocity);
    VectorScale(ps->velocity, made.serverTime ? 1000.0f / msec : 0, ps->velocity);
    VectorCopy(pl->origin, ps->origin);
    CG_DemoViewAngles(pl, ps->viewangles);

    // their eyes' height, from the box around them
    IntegerToBoundingBox(pl->solid, mins, maxs);
    if (pl->eFlags & EF_DEAD) {
        ps->viewheight = DEAD_VIEWHEIGHT;
    } else if (maxs[2] <= CROUCH_MAXS_Z) {
        ps->viewheight = CROUCH_VIEWHEIGHT;
    } else {
        ps->viewheight = CG_DemoTakesOff(pl) ? JUMP_START_VIEWHEIGHT : DEFAULT_VIEWHEIGHT;
    }

    ps->clientNum = cg.clientNum;
    ps->pm_type   = PM_NORMAL;
    ps->pm_flags &= PMF_NO_HUD | PMF_NO_WEAPONBAR;
    ps->fov                           = cg_fov->value;
    ps->stats[STAT_INFOCLIENT_HEALTH] = pl->eFlags & EF_DEAD ? 0 : DEMO_NO_HEALTH;
    VectorClear(ps->damage_angles);
    VectorSet4(ps->blend, 0, 0, 0, 0);

    made.client     = pl->number;
    made.serverTime = serverTime;
    made.pitch      = ps->viewangles[PITCH];
    VectorCopy(pl->origin, made.origin);
}

/*
===============
CG_DemoView_Snapshot

Called for each snapshot read from the client, before the cgame uses it. A player whom the demo hasn't had yet
can't be shown: it's as recorded till then
===============
*/
void CG_DemoView_Snapshot(snapshot_t *snap)
{
    playerState_t *ps = &snap->ps;
    entityState_t *pl;
    demoView_t     view;
    qboolean       own, followed;

    if (!cg.demoPlayback) {
        return;
    }

    cgi.DemoView(snap->serverTime, &view);
    own      = view.client == ps->clientNum;
    followed = !own && (ps->pm_flags & FOLLOWING) == FOLLOWING && view.client == ps->stats[STAT_INFOCLIENT];
    if (view.type == DEMOVIEW_RECORDED || (view.type == DEMOVIEW_EYES && own) || (ps->pm_flags & PMF_INTERMISSION)) {
        return;
    }

    pl = CG_FollowEyes_Player(snap, view.client, own || followed ? ps->origin : NULL);
    if (!pl) {
        return;
    }

    if (own) {
        ps->stats[STAT_INFOCLIENT_HEALTH] = ps->stats[STAT_HEALTH] * 100 / Q_max(1, ps->stats[STAT_MAXHEALTH]);
    } else if (!followed) {
        CG_DemoMakePlayerState(ps, pl, snap->serverTime);
        // the parts of the level the recorder can't see are drawn too
        memset(snap->areamask, 0, sizeof(snap->areamask));
    }

    ps->pm_flags = (ps->pm_flags & ~PMF_TURRET) | FOLLOWING;
    ps->camera_flags &= CF_CAMERA_CUT_BIT;
    ps->stats[STAT_INFOCLIENT] = view.client;
    VectorClear(ps->camera_posofs);
    if (view.type != DEMOVIEW_BEHIND) {
        return;
    }

    ps->clientNum                   = ENTITYNUM_NONE;
    ps->fov                         = cg_fov->value;
    ps->fLeanAngle                  = AngleNormalize180(pl->bone_angles[PELVIS_TAG][ROLL]) / 0.8f;
    ps->activeItems[1]              = -1;
    ps->stats[STAT_EQUIPPED_WEAPON] = 0;
    ps->stats[STAT_INZOOM]          = 0;
    ps->stats[STAT_CROSSHAIR]       = 0;
    ps->stats[STAT_DAMAGEDIR]       = 0;
    ps->stats[STAT_HEALTH]          = ps->stats[STAT_INFOCLIENT_HEALTH];
    ps->stats[STAT_MAXHEALTH]       = 100;
    VectorSet4(ps->blend, 0, 0, 0, 0);
}

/*
===============
CG_DemoView_Camera

The camera behind the player shown, for this frame
===============
*/
void CG_DemoView_Camera(void)
{
    static const vec3_t  mins = {-2, -2, -2}, maxs = {2, 2, 2};
    const playerState_t *ps   = &cg.snap->ps;
    const playerState_t *next = cg.nextSnap ? &cg.nextSnap->ps : ps;
    const int            client = ps->stats[STAT_INFOCLIENT];
    vec3_t               eye, forward, right, up, end;
    trace_t              trace;
    float                f = cg.frameInterpolation;
    int                  i;

    if (!cg.demoPlayback || ps->clientNum != ENTITYNUM_NONE) {
        return;
    }
    if (next->clientNum != ps->clientNum || next->stats[STAT_INFOCLIENT] != client || !cg_entities[client].interpolate) {
        next = ps;
    }

    for (i = 0; i < 3; i++) {
        eye[i]              = ps->origin[i] + f * (next->origin[i] - ps->origin[i]);
        cg.camera_angles[i] = LerpAngle(ps->viewangles[i], next->viewangles[i], f);
    }
    eye[2] += ps->viewheight + f * (next->viewheight - ps->viewheight);

    AngleVectors(cg.camera_angles, forward, right, up);
    VectorMA(eye, BEHIND_FORWARD, forward, end);
    VectorMA(end, BEHIND_UP, up, end);
    VectorMA(end, BEHIND_LEAN * LerpAngle(ps->fLeanAngle, next->fLeanAngle, f), right, end);
    CG_Trace(&trace, eye, mins, maxs, end, client, MASK_SPECTATEFOLLOW, qfalse, qtrue, "Demo Camera");

    VectorCopy(trace.endpos, cg.camera_origin);
    cg.camera_angles[PITCH] += BEHIND_PITCH * trace.fraction;
}
