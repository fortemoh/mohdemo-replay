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

// stars the words of cl_censor out: of a command of the server, and of the players' names in the gamestate
void CL_DemoCensorCommand(char *command);
void CL_DemoCensorNames(void);
// whether a demo doesn't show a message in the middle of the screen
bool CL_DemoHidesCenterPrint(const char *text);
// whether a player has died since the current round began, by the demo's index
bool CL_DemoDeadThisRound(int client);

// cgame's
void CL_DemoView(int serverTime, demoView_t *view);
void CL_DemoBaseline(int number, entityState_t *state);
int  CL_DemoShots(int client, int startTime, int endTime, demoShotInfo_t *shots, int maxShots);
