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

// cl_demo.h: playing demos (cl_demo.cpp)

#pragma once

#include "client.h"

#ifdef BUILD_DEMO_REPLAY

void CL_DemoInit(void);
void CL_DemoShutdown(void);

// at the start of a client frame that lasts msec; returns how long it lasts in the game
int  CL_DemoFrame(int msec);
// after each message read from the demo
void CL_DemoMessage(void);
// the client disconnects
void CL_DemoStopped(void);
// CL_ClearState for a gamestate in the middle of a demo
void CL_DemoClearState(void);
// what's read isn't shown nor played
bool CL_DemoSeeking(void);

// the number of the clip playing, if it's to be shown, over all the rest
void CL_DemoDrawNumber(void);

// whether a demo doesn't show a message in the middle of the screen
bool CL_DemoHidesCenterPrint(const char *text);
// whether round-mode deaths come from the demo's index rather than the scoreboard cvar
bool CL_DemoTracksDeaths(int gametype);
// whether a player has died since the current round began, by the demo's index
bool CL_DemoDeadThisRound(int client);

// cgame's
void CL_DemoView(int serverTime, demoView_t *view);
void CL_DemoBaseline(int number, entityState_t *state);
int  CL_DemoShots(int client, int startTime, int endTime, demoShotInfo_t *shots, int maxShots);

#else

void CL_PlayDemo_f(void);

static inline void CL_DemoInit(void) { Cmd_AddCommand("demo", CL_PlayDemo_f); }
static inline void CL_DemoShutdown(void) { Cmd_RemoveCommand("demo"); }
static inline int  CL_DemoFrame(int msec) { return msec; }
static inline void CL_DemoMessage(void) {}
static inline void CL_DemoStopped(void) {}
static inline void CL_DemoClearState(void) { CL_ClearState(); }
static inline bool CL_DemoSeeking(void) { return false; }
static inline void CL_DemoDrawNumber(void) {}
static inline bool CL_DemoHidesCenterPrint(const char *text) { (void)text; return false; }
static inline bool CL_DemoTracksDeaths(int gametype) { (void)gametype; return false; }
static inline bool CL_DemoDeadThisRound(int client) { (void)client; return false; }

static inline void CL_DemoView(int serverTime, demoView_t *view)
{
    (void)serverTime;
    memset(view, 0, sizeof(*view));
    view->type   = DEMOVIEW_RECORDED;
    view->client = -1;
}

static inline void CL_DemoBaseline(int number, entityState_t *state)
{
    (void)number;
    memset(state, 0, sizeof(*state));
}

static inline int CL_DemoShots(int client, int startTime, int endTime, demoShotInfo_t *shots, int maxShots)
{
    (void)client; (void)startTime; (void)endTime; (void)shots; (void)maxShots;
    return 0;
}

#endif // BUILD_DEMO_REPLAY
