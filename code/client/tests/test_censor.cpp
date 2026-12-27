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

// test_censor.cpp: what CL_Censor stars out

#include "../cl_censor.h"

#include <cstdio>
#include <string>

static const char *const WORDS = "nigger, nigga, negro faggot fag gay homo nazi hitler kkk jew";

static const char *const CASES[][2] = {
    // any case, look-alikes, repeats, accents, anything between the letters
    {"NiGGeR",         "******"      },
    {"n1gg3r",         "******"      },
    {"niiiggerrr",     "**********"  },
    {"niqqa",          "*****"       },
    {"f@gg0t",         "******"      },
    {"N\xe9gro",       "*****"       },
    {"N\xc9GRO",       "*****"       },
    {"n.i.g.g.e.r",    "*.*.*.*.*.*" },
    {"N@Z!",           "****"        },
    {"^1ni^2gger",     "^1**^2****"  },
    // in a word, and in each word
    {"gaymer #inc",    "***mer #inc" },
    {"legend homo",    "legend ****" },
    // spelled out, a letter a word
    {"n i g g e r",    "* * * * * *" },
    {"a b g a y x",    "a b * * * x" },
    // not across words, nor with a letter less than it has twice
    {"Mega Yoshi",     "Mega Yoshi"  },
    {"Nigeria",        "Nigeria"     },
    {"kk",             "kk"          },
    {"hello world",    "hello world" },
};

int main()
{
    int failed = 0;

    for (const auto& [text, wanted] : CASES) {
        std::string got = text;

        CL_Censor(&got[0], got.size(), WORDS);
        if (got != wanted) {
            printf("\"%s\" became \"%s\", not \"%s\"\n", text, got.c_str(), wanted);
            failed++;
        }
    }

    std::string some = "gay gay", none = "gay";
    CL_Censor(&some[0], 3, WORDS);
    CL_Censor(&none[0], none.size(), "");
    if (some != "*** gay" || none != "gay") {
        printf("\"%s\" and \"%s\", not \"*** gay\" and \"gay\"\n", some.c_str(), none.c_str());
        failed++;
    }
    return failed != 0;
}
