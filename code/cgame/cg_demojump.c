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

// cg_demojump.c: a jump in the time of a demo, which skips snapshots
//
// What the messages read on the way left (tracers, effects) is dropped, and the
// snapshot from before the jump is made one from before a restart of the server:
// the rest of the cgame starts again from the snapshot jumped to, as it does then.

#include "cg_local.h"
#include "cg_parsemsg.h"

static int      demoJumps;   // demoView_t's, at the last frame
static qboolean demoJumped;  // this frame comes after one
static int      demoGunTime; // when the view model's animation began, at the last one

void CG_DemoInit(void)
{
    demoJumps   = 0;
    demoJumped  = qfalse;
    demoGunTime = 0;
    CG_DemoView_Init();
    CG_DemoGuns_Init();
    CG_DemoAim_Init();
}

qboolean CG_DemoJumped(void)
{
    return demoJumped;
}

void CG_DemoGunAnimStart(float *animStart)
{
    // after a jump the animation is where it is by then; this frame's time is added below
    if (demoJumped && !CG_FollowEyes_PlayerState()) {
        *animStart = (cg.time - demoGunTime - cg.frametime) / 1000.0f;
    }
}

// the last snapshot from before the time to draw, or that has it
static int CG_DemoSnapshotAt(int serverTime)
{
    // only the last ones are kept (PACKET_BACKUP)
    snapshot_t *snap = &cg.activeSnapshots[cg.snap == &cg.activeSnapshots[0]];
    int         latest, latestTime, number;

    cgi.GetCurrentSnapshotNumber(&latest, &latestTime);
    for (number = latest; number > latest - 32; number--) {
        if (cgi.GetSnapshot(number, snap) && snap->serverTime <= serverTime) {
            break;
        }
    }
    return number;
}

void CG_DemoJump(void)
{
    demoView_t view;

    if (!cg.demoPlayback) {
        demoJumped = qfalse;
        return;
    }
    cgi.DemoView(cg.time, &view);
    demoJumped = !cg.snap || view.jumps != demoJumps;
    if (!demoJumped) {
        return;
    }
    demoJumps   = view.jumps;
    demoGunTime = view.gunTime;

    CG_ClearBulletEffects();
    CG_ClearPendingEffects();
    CG_FollowEyes_Init();
    CG_DemoView_Init();
    CG_DemoGuns_Init();
    CG_DemoAim_Init();
    CG_DemoFindDoors();

    // the view model's gun and animation are new, with nothing to blend from
    cgi.anim->g_iLastEquippedWeaponStat = -1;
    cgi.anim->g_iLastVMAnimChanged      = -1;

    if (cg.snap) {
        cgs.processedSnapshotNum = CG_DemoSnapshotAt(cg.time) - 1;
        cg.nextSnap              = NULL;
        cg.snap->serverTime      = 0;
    }
}
