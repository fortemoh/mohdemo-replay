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
        return;
    }
    cgi.DemoView(cg.time, &view);
    cg.demoJumped = !cg.snap || view.jumps != cg.demoJumps;
    if (!cg.demoJumped) {
        return;
    }
    cg.demoJumps   = view.jumps;
    cg.demoGunTime = view.gunTime;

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
