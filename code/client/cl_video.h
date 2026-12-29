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

// cl_video.h: records what the game shows and plays into a video, through FFmpeg (cl_video.cpp)

#pragma once

#include <string>

#ifdef BUILD_DEMO_REPLAY

void CL_VideoInit(void);

// into videos/<name>.mp4 of the game's folder. Returns what went wrong, "" for nothing
std::string CL_VideoStart(const char *name);
std::string CL_VideoStop(void);

const char *CL_VideoFile(void); // "" when not recording
bool        CL_VideoFailed(void); // FFmpeg doesn't take any more
int         CL_VideoFrames(void); // in the video recorded, or the last one

// the game time from the last frame of the video to the next, and what's left of a msec at the last
int   CL_VideoFrameMsec(void);
float CL_VideoRenderFraction(void);

// before the frame drawn next is, for it to be in the video
void CL_VideoTakeFrame(void);
// once its sounds have started
void CL_VideoTakeSound(void);
// a frame's pixels, on the renderer's readback thread
void CL_VideoWriteFrame(const unsigned char *pixels, int size);

#else

#include "../qcommon/qcommon.h"

static inline void        CL_VideoInit(void) {}
static inline std::string CL_VideoStart(const char *name) { (void)name; return {}; }
static inline std::string CL_VideoStop(void) { return {}; }
static inline const char *CL_VideoFile(void) { return ""; }
static inline bool        CL_VideoFailed(void) { return false; }
static inline int         CL_VideoFrames(void) { return 0; }
static inline int         CL_VideoFrameMsec(void) { return 0; }
static inline float       CL_VideoRenderFraction(void) { return Com_RenderTimeFraction(); }
static inline void        CL_VideoTakeFrame(void) {}
static inline void        CL_VideoTakeSound(void) {}
static inline void        CL_VideoWriteFrame(const unsigned char *pixels, int size) { (void)pixels; (void)size; }

#endif // BUILD_DEMO_REPLAY
