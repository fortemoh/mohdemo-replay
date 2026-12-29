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

// demo_standalone.cpp: what the message code takes from the client, for programs without it

#include "../qcommon/q_shared.h"
#include "../qcommon/qcommon.h"

static cvar_t protocol = {};
static cvar_t shownet  = {};

cvar_t *com_protocol = [] {
    protocol.integer = PROTOCOL_MOH;
    return &protocol;
}();
extern "C" {
cvar_t *cl_shownet = &shownet;
}
