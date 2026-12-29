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

#define MAX_DOORS 128

static entityState_t doors[MAX_DOORS]; // see CG_DemoFindDoors
static int           numDoors;

static cvar_t *cg_demoscope;
static cvar_t *cg_followedModel;
static cvar_t *cg_followedGermanModel;

#define MAX_ANGLE_HISTORY 4

typedef struct {
    int   serverTime;
    float angles[2]; // pitch, yaw
} demoAngleSample_t;

// the player whose playerstate was made last from their entity, as it had them
static struct {
    int               client;
    int               serverTime;
    vec3_t            origin;
    vec3_t            velocity;
    float             pitch; // while they lived
    demoAngleSample_t history[MAX_ANGLE_HISTORY];
    int               numHistory;
    int               behindClient;
    float             behindViewHeight;
} made;

void CG_DemoView_Init(void)
{
    memset(&made, 0, sizeof(made));
}

qboolean CG_DemoFollowEyes(const snapshot_t *snap)
{
    demoView_t view;

    cgi.DemoView(snap->serverTime, &view);
    return view.type == DEMOVIEW_EYES;
}

static void CG_DemoRecordAngles(int serverTime, const vec3_t angles)
{
    if (made.numHistory > 0 && made.history[made.numHistory - 1].serverTime == serverTime) {
        made.history[made.numHistory - 1].angles[PITCH] = angles[PITCH];
        made.history[made.numHistory - 1].angles[YAW]   = angles[YAW];
        return;
    }
    if (made.numHistory == MAX_ANGLE_HISTORY) {
        memmove(&made.history[0], &made.history[1], (MAX_ANGLE_HISTORY - 1) * sizeof(made.history[0]));
        made.numHistory--;
    }
    made.history[made.numHistory].serverTime    = serverTime;
    made.history[made.numHistory].angles[PITCH] = angles[PITCH];
    made.history[made.numHistory].angles[YAW]   = angles[YAW];
    made.numHistory++;
}

/*
===============
CG_DemoSmoothAngles

Uniform quadratic B-spline over consecutive background-player snapshots
(t0, t1, t2): strictly C1 continuous across 20 Hz snapshot boundaries,
zero overshoot (convex hull), and smooths 4-bone pitch quantization jitter
===============
*/
qboolean CG_DemoSmoothAngles(int client, int t1, int t2, float frac, float out[2])
{
    const demoAngleSample_t *s0 = NULL, *s1 = NULL, *s2 = NULL;
    float                    dt01, dt12, u, w0, w2;
    int                      i, j;

    if (!made.numHistory || client != made.client || t2 <= t1) {
        return qfalse;
    }
    for (i = 1; i + 1 < made.numHistory; i++) {
        if (made.history[i].serverTime == t1 && made.history[i + 1].serverTime == t2) {
            s0 = &made.history[i - 1];
            s1 = &made.history[i];
            s2 = &made.history[i + 1];
            break;
        }
    }
    if (!s0) {
        return qfalse;
    }

    dt01 = (float)(s1->serverTime - s0->serverTime);
    dt12 = (float)(s2->serverTime - s1->serverTime);
    if (dt01 <= 0 || dt01 > 250 || dt12 <= 0 || dt12 > 250) {
        return qfalse;
    }

    u  = Q_clamp_float(frac, 0.0f, 1.0f);
    w0 = -0.5f * (1.0f - u) * (1.0f - u);
    w2 = 0.5f * u * u;
    for (j = 0; j < 2; j++) {
        const float d01 = AngleSubtract(s1->angles[j], s0->angles[j]);
        const float d12 = AngleSubtract(s2->angles[j], s1->angles[j]);

        out[j] = s1->angles[j] + w0 * d01 + w2 * d12;
    }
    return qtrue;
}

/*
===============
CG_DemoTakesOff

Whether a player begins a jump: the server has their eyes lower then
===============
*/
static qboolean CG_DemoTakesOff(const entityState_t *pl)
{
    dtiki_t *tiki = CG_FollowEyes_BodyTiki(pl);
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
static void CG_DemoMakePlayerState(snapshot_t *snap, const entityState_t *pl, qboolean kept)
{
    playerState_t *ps   = &snap->ps;
    const int      msec = snap->serverTime - made.serverTime;
    const float    zoom = CG_DemoScope(snap, pl);
    vec3_t         mins, maxs;

    if (pl->number != made.client || (!kept && (msec <= 0 || msec > 1000))) {
        memset(&made, 0, sizeof(made));
        VectorCopy(pl->origin, made.origin);
    }

    if (kept) {
        // out of PVS for a moment: carry last velocity without resetting the origin timestamp
        VectorCopy(made.velocity, ps->velocity);
    } else {
        VectorSubtract(pl->origin, made.origin, ps->velocity);
        VectorScale(ps->velocity, made.serverTime ? 1000.0f / msec : 0, ps->velocity);
        VectorCopy(ps->velocity, made.velocity);
    }
    VectorCopy(pl->origin, ps->origin);
    CG_DemoViewAngles(pl, ps->viewangles);

    // their eyes' height, from the box around them (both crouch-still and crouch-moving use CROUCH_VIEWHEIGHT)
    IntegerToBoundingBox(pl->solid, mins, maxs);
    if (pl->eFlags & EF_DEAD) {
        ps->viewheight = DEAD_VIEWHEIGHT;
    } else if (maxs[2] > 0 && maxs[2] <= CROUCH_RUN_MAXS_Z) {
        ps->viewheight = CROUCH_VIEWHEIGHT;
    } else {
        ps->viewheight = CG_DemoTakesOff(pl) ? JUMP_START_VIEWHEIGHT : DEFAULT_VIEWHEIGHT;
    }

    // marks this synthetic snapshot as a spectator following view.client so CG_FollowEyes_Snapshot picks it up
    ps->clientNum = cg.clientNum;
    ps->pm_type   = PM_NORMAL;
    ps->pm_flags &= PMF_NO_HUD | PMF_NO_WEAPONBAR;
    ps->fov                           = zoom ? zoom : cg_fov->value;
    ps->stats[STAT_INFOCLIENT_HEALTH] = pl->eFlags & EF_DEAD ? 0 : DEMO_NO_HEALTH;
    ps->stats[STAT_WEAPONS]           = 0;
    ps->stats[STAT_EQUIPPED_WEAPON]   = 0;
    ps->stats[STAT_AMMO]              = 0;
    ps->stats[STAT_MAXAMMO]           = 0;
    ps->stats[STAT_CLIPAMMO]          = 0;
    ps->stats[STAT_MAXCLIPAMMO]       = 0;
    ps->stats[STAT_INZOOM]            = 0;
    ps->stats[STAT_DAMAGEDIR]         = 0;
    ps->stats[STAT_ATTACKERCLIENT]    = -1;
    ps->activeItems[1]                = -1;
    memset(ps->ammo_name_index, 0, sizeof(ps->ammo_name_index));
    memset(ps->ammo_amount, 0, sizeof(ps->ammo_amount));
    VectorClear(ps->damage_angles);
    VectorSet4(ps->blend, 0, 0, 0, 0);

    made.client = pl->number;
    made.pitch  = ps->viewangles[PITCH];
    if (!kept) {
        made.serverTime = snap->serverTime;
        VectorCopy(pl->origin, made.origin);
        if (pl->eFlags & EF_DEAD) {
            made.numHistory = 0;
        } else {
            CG_DemoRecordAngles(snap->serverTime, ps->viewangles);
        }
    }
}

/*
===============
CG_DemoFindDoors

The level's doors that start closed, by the entities of its map, as the demo has them from its start
===============
*/
void CG_DemoFindDoors(void)
{
    byte          isDoor[MAX_MODELS] = {0};
    char          key[MAX_TOKEN_CHARS];
    char         *text = cgi.CM_EntityString();
    entityState_t es;
    qboolean      door = qfalse, open = qfalse;
    int           model = 0, i;

    numDoors = 0;
    for (;;) {
        Q_strncpyz(key, COM_Parse(&text), sizeof(key));
        if (!text) {
            break;
        }
        if (key[0] == '{') {
            door = open = qfalse;
            model       = 0;
        } else if (key[0] == '}') {
            if (door && !open && model > 0 && model < MAX_MODELS) {
                isDoor[model] = qtrue;
            }
        } else {
            const char *value = COM_Parse(&text);

            if (!Q_stricmp(key, "classname")) {
                door = !Q_stricmp(value, "func_rotatingdoor") || !Q_stricmp(value, "func_door");
            } else if (!Q_stricmp(key, "model") && value[0] == '*') {
                model = atoi(value + 1);
            } else if (!Q_stricmp(key, "spawnflags")) {
                open = atoi(value) & 1; // DOOR_START_OPEN
            }
        }
    }

    for (i = MAX_CLIENTS; i < ENTITYNUM_WORLD && numDoors < MAX_DOORS; i++) {
        cgi.DemoBaseline(i, &es);
        if (es.solid == SOLID_BMODEL && es.modelindex > 0 && es.modelindex < MAX_MODELS && isDoor[es.modelindex]) {
            doors[numDoors++] = es;
        }
    }
}

/*
===============
CG_DemoAddDoors

Puts the doors a snapshot doesn't have in it: the recorder can't see them, so by a player elsewhere there would be a
hole in the wall. They're closed, as a door is unless someone is at it
===============
*/
static void CG_DemoAddDoors(snapshot_t *snap)
{
    byte sent[MAX_GENTITIES] = {0};
    int  i;

    for (i = 0; i < snap->numEntities; i++) {
        sent[snap->entities[i].number] = qtrue;
    }
    for (i = 0; i < numDoors && snap->numEntities < MAX_ENTITIES_IN_SNAPSHOT; i++) {
        if (!sent[doors[i].number]) {
            snap->entities[snap->numEntities++] = doors[i];
        }
    }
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
    // stock servers can leave an unspawned spectator's ps->clientNum at 0, so a spectating snapshot is only a
    // player's own first-person state under Reloaded's server-side first-person follow (SVF_VIEWCLIENT)
    own = view.client == ps->clientNum
        && (!(ps->pm_flags & PMF_SPECTATING)
            || (!(ps->pm_flags & PMF_CAMERA_VIEW) && ps->clientNum != cg.clientNum
                && ps->clientNum == ps->stats[STAT_INFOCLIENT]));
    followed = !own && (ps->pm_flags & FOLLOWING) == FOLLOWING && view.client == ps->stats[STAT_INFOCLIENT];
    CG_DemoGuns(snap, view.type != DEMOVIEW_RECORDED && !own && !followed);
    if (view.type == DEMOVIEW_RECORDED || (view.type == DEMOVIEW_EYES && own) || (ps->pm_flags & PMF_INTERMISSION)) {
        return;
    }

    const int hadEntities = snap->numEntities;
    pl = CG_FollowEyes_Player(snap, view.client, own || followed ? ps->origin : NULL);
    if (!pl) {
        return;
    }

    if (own) {
        ps->stats[STAT_INFOCLIENT_HEALTH] = ps->stats[STAT_HEALTH] * 100 / Q_max(1, ps->stats[STAT_MAXHEALTH]);
    } else if (!followed) {
        CG_DemoMakePlayerState(snap, pl, snap->numEntities > hadEntities);
        // the parts of the level the recorder can't see are drawn too
        memset(snap->areamask, 0, sizeof(snap->areamask));
        CG_DemoAddDoors(snap);
    }

    ps->pm_flags = (ps->pm_flags & ~PMF_TURRET) | FOLLOWING;
    ps->camera_flags &= CF_CAMERA_CUT_BIT;
    ps->stats[STAT_INFOCLIENT] = view.client;
    VectorClear(ps->camera_posofs);
    if (view.type != DEMOVIEW_BEHIND) {
        return;
    }

    ps->clientNum = ENTITYNUM_NONE;
    if (!cg_demoscope) {
        cg_demoscope = cgi.Cvar_Get("cg_demoscope", "1", 0);
    }
    if (!cg_demoscope->integer) {
        ps->fov = cg_fov->value;
    } else if (own && ps->stats[STAT_INZOOM] > 0 && ps->stats[STAT_INZOOM] < 60) {
        ps->fov = ps->stats[STAT_INZOOM];
    } else if (ps->fov <= 0 || ps->fov >= 60) {
        ps->fov = cg_fov->value;
    }
    ps->fLeanAngle             = AngleNormalize180(pl->bone_angles[PELVIS_TAG][ROLL]) / 0.8f;
    ps->stats[STAT_INZOOM]     = 0;
    ps->stats[STAT_CROSSHAIR]  = 0;
    ps->stats[STAT_DAMAGEDIR]  = 0;
    ps->stats[STAT_HEALTH]     = Q_max(0, ps->stats[STAT_INFOCLIENT_HEALTH]);
    ps->stats[STAT_MAXHEALTH]  = 100;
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
    vec3_t               eye, traceStart, forward, right, up, end;
    trace_t              trace;
    float                f = cg.frameInterpolation, vh;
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
    if (next != ps && cg.nextSnap) {
        float smooth[2];

        if (CG_DemoSmoothAngles(client, cg.snap->serverTime, cg.nextSnap->serverTime, f, smooth)) {
            cg.camera_angles[PITCH] = smooth[PITCH];
            cg.camera_angles[YAW]   = smooth[YAW];
        }
    }
    vh = ps->viewheight + f * (next->viewheight - ps->viewheight);
    if (ps->stats[STAT_INFOCLIENT_HEALTH] == DEMO_NO_HEALTH) {
        if (made.behindClient != client || !made.behindViewHeight) {
            made.behindClient     = client;
            made.behindViewHeight = vh;
        } else {
            const float delta = vh - made.behindViewHeight;
            const float step  = (cg.frametime / 1000.0f) * delta * 12.5f;

            if (fabsf(delta) <= fabsf(step) || fabsf(delta) < 0.1f) {
                made.behindViewHeight = vh;
            } else {
                made.behindViewHeight += step;
            }
        }
        vh = made.behindViewHeight;
    }
    eye[2] += vh;
    if (cg.camera_fov < cg_fov->value - 0.5f && ps->stats[STAT_INFOCLIENT_HEALTH] == DEMO_NO_HEALTH) {
        CG_DemoAim_Behind(client, eye, cg.camera_angles);
    }

    AngleVectors(cg.camera_angles, forward, right, up);
    VectorMA(eye, BEHIND_FORWARD, forward, end);
    VectorMA(end, BEHIND_UP, up, end);
    VectorMA(end, BEHIND_LEAN * LerpAngle(ps->fLeanAngle, next->fLeanAngle, f), right, end);

    // stock servers start the collision trace near the top of the player's box (Player::GetSpectateFollowOrientation)
    VectorCopy(eye, traceStart);
    if (client >= 0 && client < MAX_CLIENTS && cg_entities[client].currentValid
        && cg_entities[client].currentState.solid) {
        vec3_t bmins, bmaxs;

        IntegerToBoundingBox(cg_entities[client].currentState.solid, bmins, bmaxs);
        if (bmaxs[2] > 2) {
            traceStart[2] = eye[2] - vh + bmaxs[2] - 2.0f;
        }
    }
    CG_Trace(&trace, traceStart, mins, maxs, end, client, MASK_SPECTATEFOLLOW, qfalse, qtrue, "Demo Camera");

    VectorCopy(trace.endpos, cg.camera_origin);
    cg.camera_angles[PITCH] += BEHIND_PITCH * trace.fraction;
}

/*
===============
CG_DemoShowsOther

Whether a demo shows someone the recorder isn't, whom the server didn't tell what it told them
===============
*/
qboolean CG_DemoShowsOther(void)
{
    const playerState_t *shown = cg.demoPlayback ? CG_FollowEyes_PlayerState() : NULL;

    return shown && shown->stats[STAT_INFOCLIENT] != cg.clientNum;
}

/*
===============
CG_DemoSkin

Gives the player a demo shows from behind the model chosen for their team (cg_followedModel,
cg_followedGermanModel), if any. Not from their eyes: some have no arms there, which the gun is in
===============
*/
void CG_DemoSkin(const entityState_t *es, refEntity_t *model)
{
    static char          missing[2][MAX_QPATH];
    const qboolean       axis = (es->eFlags & EF_AXIS) != 0;
    const playerState_t *ps   = &cg.snap->ps;
    const char          *name;
    qhandle_t            handle;
    dtiki_t             *tiki;

    if (!cg.demoPlayback || !(ps->pm_flags & PMF_CAMERA_VIEW) || es->number != ps->stats[STAT_INFOCLIENT]
        || es->eType != ET_PLAYER) {
        return;
    }

    if (!cg_followedModel) {
        cg_followedModel       = cgi.Cvar_Get("cg_followedModel", "", 0);
        cg_followedGermanModel = cgi.Cvar_Get("cg_followedGermanModel", "", 0);
    }
    name = (axis ? cg_followedGermanModel : cg_followedModel)->string;
    if (!name[0] || !strcmp(name, missing[axis])) {
        return;
    }

    handle = cgi.R_RegisterModel(va("models/player/%s.tik", name));
    tiki   = handle ? cgi.R_Model_GetHandle(handle) : NULL;
    if (!tiki) {
        cgi.Printf("There's no player model %s\n", name);
        Q_strncpyz(missing[axis], name, sizeof(missing[axis]));
        return;
    }
    model->hModel    = handle;
    model->tiki      = tiki;
    model->hOldModel = cgs.model_draw[es->modelindex];
}

/*
===============
CG_DemoHidesPrint

Whether a demo doesn't show a message: chat, what the recorder picked up (in yellow), players coming and going,
and what the server told of the bombs or the recorder alone. The kills are shown
===============
*/
static qboolean CG_DemoHidesPrint(const char *text)
{
    // how they end, as English, French and German servers tell them
    static const char *const ends[] = {
        " has entered the battle",
        " has left the battle",
        " has joined the Allies",
        " has joined the Axis",
        " is preparing for deployment",
        "Will switch to new weapon next time you respawn",
        "A Bomb has been planted!",
        "A Bomb has been defused!",
        "A bomb is still set!",
        "La bombe est en place.",
        "La bombe vient d'\xeatre d\xe9samorc\xe9" "e.",
        "Bombe wurde platziert.",
    };
    size_t len, endLen;
    int    i;

    if (text[0] == HUD_MESSAGE_YELLOW[0] || text[0] == HUD_MESSAGE_CHAT_WHITE[0]) {
        return qtrue;
    }
    if (text[0] != HUD_MESSAGE_WHITE[0]) {
        return qfalse;
    }
    text++;

    // the recorder's, not seen from their eyes
    if (CG_FollowEyes_PlayerState() && !strncmp(text, "You killed ", 11)) {
        return qtrue;
    }

    len = strlen(text);
    if (len && text[len - 1] == '\n') {
        len--;
    }
    for (i = 0; i < (int)ARRAY_LEN(ends); i++) {
        endLen = strlen(ends[i]);
        if (len >= endLen && !strncmp(text + len - endLen, ends[i], endLen)) {
            return qtrue;
        }
    }
    return qfalse;
}

/*
===============
CG_DemoHides

Whether a demo doesn't run a command of the server: a message it hides, one of the time jumped over, or, of
those run as the recorder's own, any but sounds and music (menus, settings)
===============
*/
qboolean CG_DemoHides(const char *cmd)
{
    const qboolean stuffed = !strcmp(cmd, "stufftext");

    if (!cg.demoPlayback) {
        return qfalse;
    }
    if (!strcmp(cmd, "svlag") || !strcmp(cmd, "stopwatch")) {
        return qtrue;
    }
    if (CG_DemoJumped() && (stuffed || strstr(cmd, "print"))) {
        return qtrue;
    }
    if (stuffed) {
        const char *text = cgi.Argv(1);

        return Q_stricmpn(text, "tm", 2) && Q_stricmpn(text, "play", 4) && Q_stricmpn(text, "stopmp3", 7);
    }
    return !strcmp(cmd, "print") && CG_DemoHidesPrint(cgi.Argv(1));
}

/*
===============
CG_DemoHidesHudText

Whether a demo doesn't show a text a server put on the screen: its welcome or address, also while it's typed out
letter by letter
===============
*/
qboolean CG_DemoHidesHudText(const char *text)
{
    static const char *const words[] = {"welcome", "www.", "visit"};
    size_t                   len;
    int                      i;

    if (!cg.demoPlayback) {
        return qfalse;
    }

    while (*text == ' ') {
        text++;
    }
    len = strlen(text);
    for (i = 0; i < (int)ARRAY_LEN(words); i++) {
        if (Q_stristr(text, words[i]) || (len && len < strlen(words[i]) && !Q_stricmpn(text, words[i], len))) {
            return qtrue;
        }
    }
    return qfalse;
}
