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

// cg_demoguns.c: the guns a demo doesn't have in the hands of players it has, and holstered ones hidden
//
// A gun is an entity of its own, which the recorder may not have been sent though they were sent the player. What the
// player's body does still tells what they hold and when it fires ("smg_stand_run_fire"). So the last gun seen in
// their hands that goes with that is put back, else one of their team's that does, else any of the level's.
// Weapons some servers' mods attach to players' bodies (not their hands) are left out unless cg_demoholsters is set.

#include "cg_local.h"

// the number of the gun put in a player's hands: the highest ones, which a server hardly gets to
#define GUN_NUMBER(client) (ENTITYNUM_WORLD - 2 - (client))

// a main one, a pistol, a grenade, and one more
#define GUNS_HELD 4

static cvar_t *cg_demoholsters;

static struct {
    int   held[GUNS_HELD]; // the models of the guns last seen in their hands, the newest first, 0 for none
    int   anim; // of the one put there: its animation, how far in, and the slot it's in
    float time;
    int   slot;
} guns[MAX_CLIENTS];

void CG_DemoGuns_Init(void)
{
    memset(guns, 0, sizeof(guns));
}

/*
===============
CG_DemoLastAnim

The last to start of a player's animations in a slot and the next, NULL for none
===============
*/
static const frameInfo_t *CG_DemoLastAnim(const entityState_t *pl, int slot)
{
    const frameInfo_t *fi = &pl->frameInfo[slot];

    if (fi[1].weight > 0 && (fi[0].weight <= 0 || fi[1].time < fi[0].time)) {
        fi++;
    }
    return fi->weight > 0 ? fi : NULL;
}

/*
===============
CG_DemoGunFits

Whether a gun goes with a group of animations of a player's body ("smg"): by its file's name when the body has
animations for it alone, else by its type or group too
===============
*/
static qboolean CG_DemoGunFits(int modelindex, dtiki_t *body, const char *group)
{
    dtiki_t    *tiki = modelindex ? cgi.R_Model_GetHandle(cgs.model_draw[modelindex]) : NULL;
    const char *type = CG_FollowEyes_ModelArg(tiki, "weapontype");
    const char *own  = CG_FollowEyes_ModelArg(tiki, "weapongroup");
    char        file[MAX_QPATH];

    // (a hand is empty once a grenade is thrown)
    if (!type || !Q_stricmp(type, "grenade")) {
        return qfalse;
    }

    COM_StripExtension(COM_SkipPath(CG_ConfigString(CS_MODELS + modelindex)), file, sizeof(file));
    if (cgi.Anim_NumForName(body, va("%s_crouch_idle", file)) >= 0) {
        return !Q_stricmp(file, group);
    }
    return !Q_stricmp(type, group) || (own && !Q_stricmp(own, group)) || !Q_stricmpn(file, group, strlen(group));
}

/*
===============
CG_DemoFindGun

The gun a player whose body does those animations holds, 0 for none known
===============
*/
static int CG_DemoFindGun(const entityState_t *pl, dtiki_t *body, const char *anim)
{
    const int *held = guns[pl->number].held;
    char       group[MAX_QPATH];
    int        i, j;

    // (all guns are hit with alike)
    if (held[0] && !Q_stricmpn(anim, "pistol_butt", 11)) {
        return held[0];
    }

    Q_strncpyz(group, anim, sizeof(group));
    group[strcspn(group, "_")] = 0;
    if (!group[0]) {
        return 0;
    }

    for (i = 0; i < GUNS_HELD; i++) {
        if (CG_DemoGunFits(held[i], body, group)) {
            return held[i];
        }
    }
    for (i = 0; i < MAX_CLIENTS * GUNS_HELD; i++) {
        j = i / GUNS_HELD;
        if ((cg_entities[j].currentState.eFlags & pl->eFlags & EF_ANY_TEAM)
            && CG_DemoGunFits(guns[j].held[i % GUNS_HELD], body, group)) {
            return guns[j].held[i % GUNS_HELD];
        }
    }
    for (i = 1; i < MAX_MODELS; i++) {
        if (!Q_stricmpn(CG_ConfigString(CS_MODELS + i), "models/weapons/", 15) && CG_DemoGunFits(i, body, group)) {
            return i;
        }
    }
    return 0;
}

/*
===============
CG_DemoAddGun

Puts a player's gun in their hands, doing what their body does with it
===============
*/
static void CG_DemoAddGun(snapshot_t *snap, const entityState_t *pl)
{
    static const char *const does[] = {"fire", "rechamber", "reload"};
    const frameInfo_t       *fi     = CG_DemoLastAnim(pl, 2);
    dtiki_t                 *body   = CG_DemoBodyTiki(pl);
    dtiki_t                 *tiki;
    entityState_t           *gun;
    const char              *name;
    float                    time = 0;
    int                      model, tag, anim, i;

    // the upper body's, or the whole body's when that has none of its own
    if (!fi) {
        fi = CG_DemoLastAnim(pl, 0);
    }
    name  = body && fi ? cgi.Anim_NameForNum(body, fi->index) : NULL;
    model = name ? CG_DemoFindGun(pl, body, name) : 0;
    tag   = model ? cgi.Tag_NumForName(body, "tag_weapon_right") : -1;
    if (tag < 0 || snap->numEntities == MAX_ENTITIES_IN_SNAPSHOT) {
        return;
    }

    tiki = cgi.R_Model_GetHandle(cgs.model_draw[model]);
    anim = cgi.Anim_NumForName(tiki, "idle");
    for (i = 0; i < (int)ARRAY_LEN(does); i++) {
        if (strstr(name, va("_%s", does[i])) && cgi.Anim_NumForName(tiki, does[i]) >= 0) {
            anim = cgi.Anim_NumForName(tiki, does[i]);
            time = Q_min(fi->time, cgi.Anim_Time(tiki, anim));
        }
    }
    // one that starts again goes in the next slot, as the server's, which plays its sound and flash again
    if (anim != guns[pl->number].anim || time < guns[pl->number].time) {
        guns[pl->number].slot ^= 1;
    }
    guns[pl->number].anim = anim;
    guns[pl->number].time = time;

    // a new entity's state as the server makes it (Level::AllocEdict)
    gun = &snap->entities[snap->numEntities++];
    memset(gun, 0, sizeof(*gun));
    gun->number           = GUN_NUMBER(pl->number);
    gun->eType            = ET_ITEM;
    gun->modelindex       = model;
    gun->parent           = pl->number;
    gun->tag_num          = tag;
    gun->attach_use_angles = qtrue;
    gun->beam_entnum      = ENTITYNUM_NONE;
    gun->groundEntityNum  = ENTITYNUM_NONE;
    gun->scale            = 1;
    gun->alpha            = 1;
    gun->constantLight    = 0xffffff;
    gun->renderfx         = RF_FRAMELERP;
    gun->usageIndex       = 1;
    gun->actionWeight     = 1;
    gun->quat[3]          = 1;
    VectorCopy(pl->origin, gun->origin);
    for (i = 0; i < NUM_BONE_CONTROLLERS; i++) {
        gun->bone_tag[i]     = -1;
        gun->bone_quat[i][3] = 1;
    }
    gun->frameInfo[guns[pl->number].slot].index  = anim;
    gun->frameInfo[guns[pl->number].slot].time   = time;
    gun->frameInfo[guns[pl->number].slot].weight = 1;
}

// puts it first, in the place of itself or of the oldest
static void CG_DemoNoteGun(int held[GUNS_HELD], int model)
{
    int i;

    for (i = 0; i < GUNS_HELD - 1 && held[i] != model; i++) {}
    memmove(&held[1], &held[0], i * sizeof(held[0]));
    held[0] = model;
}

/*
===============
CG_DemoBodyTiki

The model of a player's body, falling back to the default when theirs isn't installed
===============
*/
dtiki_t *CG_DemoBodyTiki(const entityState_t *pl)
{
    dtiki_t *tiki = pl->modelindex > 0 && pl->modelindex < MAX_MODELS
        ? cgi.R_Model_GetHandle(cgs.model_draw[pl->modelindex])
        : NULL;

    if (!tiki) {
        tiki = cgi.R_Model_GetHandle(cgi.R_RegisterModel(va("models/player/%s.tik", dm_playermodel->resetString)));
    }
    return tiki;
}

/*
===============
CG_DemoHolsters

Takes the weapons players carry on their bodies out of the snapshot, unless cg_demoholsters: stock weapon files
don't put them there, some servers' mods do. What's in their hands stays, and what isn't a weapon, as a clip in a
reload
===============
*/
static void CG_DemoHolsters(snapshot_t *snap)
{
    dtiki_t *body[MAX_CLIENTS] = {0};
    int      count             = 0;
    int      i;

    if (!cg_demoholsters) {
        cg_demoholsters = cgi.Cvar_Get("cg_demoholsters", "0", 0);
    }
    if (cg_demoholsters->integer) {
        return;
    }

    for (i = 0; i < snap->numEntities; i++) {
        const entityState_t *es = &snap->entities[i];

        if (es->eType == ET_PLAYER && es->number >= 0 && es->number < MAX_CLIENTS) {
            body[es->number] = CG_DemoBodyTiki(es);
        }
    }

    for (i = 0; i < snap->numEntities; i++) {
        const entityState_t *es        = &snap->entities[i];
        qboolean             holstered = qfalse;

        if (es->parent >= 0 && es->parent < MAX_CLIENTS && body[es->parent]
            && es->modelindex > 0 && es->modelindex < MAX_MODELS
            && !Q_stricmpn(CG_ConfigString(CS_MODELS + es->modelindex), "models/weapons/", 15)) {
            const char *tag = cgi.Tag_NameForNum(body[es->parent], es->tag_num & TAG_MASK);

            if (tag && Q_stricmp(tag, "tag_weapon_right") && Q_stricmp(tag, "tag_weapon_left")) {
                holstered = qtrue;
            }
        }

        if (!holstered) {
            if (count != i) {
                snap->entities[count] = snap->entities[i];
            }
            count++;
        }
    }
    snap->numEntities = count;
}

/*
===============
CG_DemoGuns

Hides holstered weapons on players' bodies, takes note of the guns in their hands in a snapshot, and with add gives
one to those who have none
===============
*/
void CG_DemoGuns(snapshot_t *snap, qboolean add)
{
    int      count;
    dtiki_t *tiki;
    int      i;

    CG_DemoHolsters(snap);
    count = snap->numEntities;
    for (i = 0; i < count; i++) {
        const entityState_t *pl = &snap->entities[i], *gun;

        if (pl->eType != ET_PLAYER || pl->number >= MAX_CLIENTS || (pl->eFlags & (EF_DEAD | EF_CLIMBWALL))) {
            continue;
        }

        gun = CG_FollowEyes_Weapon(snap, pl, &tiki);
        if (gun) {
            CG_DemoNoteGun(guns[pl->number].held, gun->modelindex);
        } else if (add && !CG_FollowEyes_OnTurret(pl)) {
            CG_DemoAddGun(snap, pl);
        }
    }
}
