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

// demo_test.h: what the demo tests check with

#pragma once

#include <cstdio>
#include <iostream>

inline int failedChecks = 0;

#define CHECK(condition)                                                                                               \
    do {                                                                                                               \
        if (!(condition)) {                                                                                            \
            printf("%s:%d: %s\n", __FILE__, __LINE__, #condition);                                                     \
            failedChecks++;                                                                                            \
        }                                                                                                              \
    } while (0)

// tells both when they differ
#define CHECK_EQUAL(value, wanted)                                                                                     \
    do {                                                                                                               \
        const auto isValue  = (value);                                                                                 \
        const auto isWanted = (wanted);                                                                                \
        if (!(isValue == isWanted)) {                                                                                  \
            std::cout << __FILE__ << ":" << __LINE__ << ": " << #value << " is " << isValue << ", not " << isWanted    \
                      << "\n";                                                                                         \
            failedChecks++;                                                                                            \
        }                                                                                                              \
    } while (0)
