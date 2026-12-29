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

// cg_demo.h: demo replay hooks into cgame (cg_demojump.c, cg_demoview.c,
// cg_demoguns.c, cg_demoaim.c). Compiled out to no-ops when BUILD_DEMO_REPLAY
// is off.

#pragma once

#ifdef __cplusplus
extern "C" {
#endif

#ifdef BUILD_DEMO_REPLAY

// Engine boundary hooks called by core cgame files
void     CG_DemoInit(void);
void     CG_DemoJump(void);
qboolean CG_DemoJumped(void);
void     CG_DemoGunAnimStart(float *animStart);
void     CG_DemoView_Snapshot(snapshot_t *snap);
void     CG_DemoView_Camera(void);
qboolean CG_DemoFollowEyes(const snapshot_t *snap);
qboolean CG_DemoShowsOther(void);
void     CG_DemoSkin(const entityState_t *es, refEntity_t *model);
qboolean CG_DemoHides(const char *cmd);
qboolean CG_DemoHidesHudText(const char *text);
void     CG_DemoAim(float kick[2]);

// Internal helpers shared between cg_demo*.c
void     CG_DemoView_Init(void);
qboolean CG_DemoSmoothAngles(int client, int t1, int t2, float frac, float out[2]);
void     CG_DemoFindDoors(void);
void     CG_DemoGuns_Init(void);
dtiki_t *CG_DemoBodyTiki(const entityState_t *pl);
void     CG_DemoGuns(snapshot_t *snap, qboolean add);
void     CG_DemoAim_Init(void);
void     CG_DemoAim_Behind(int client, const vec3_t eye, vec3_t angles);
float    CG_DemoScope(const snapshot_t *snap, const entityState_t *pl);

#else

static inline void     CG_DemoInit(void) {}
static inline void     CG_DemoJump(void) {}
static inline qboolean CG_DemoJumped(void) { return qfalse; }
static inline void     CG_DemoGunAnimStart(float *animStart) { (void)animStart; }
static inline void     CG_DemoView_Snapshot(snapshot_t *snap) { (void)snap; }
static inline void     CG_DemoView_Camera(void) {}
static inline qboolean CG_DemoFollowEyes(const snapshot_t *snap)
{
    (void)snap;
    return cg_spectatefirstperson->integer != 0;
}
static inline qboolean CG_DemoShowsOther(void) { return qfalse; }
static inline void     CG_DemoSkin(const entityState_t *es, refEntity_t *model) { (void)es; (void)model; }
static inline qboolean CG_DemoHides(const char *cmd) { (void)cmd; return qfalse; }
static inline qboolean CG_DemoHidesHudText(const char *text) { (void)text; return qfalse; }
static inline void     CG_DemoAim(float kick[2]) { (void)kick; }

#endif // BUILD_DEMO_REPLAY

#ifdef __cplusplus
}
#endif
