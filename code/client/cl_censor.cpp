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

// cl_censor.cpp: words starred out of a text, however they're spelled: any case,
// letters repeated, look-alike digits and signs (n1gg3r, f@g), accents, colour
// codes or anything else between the letters, letters spelled out (g a y)
//
// A word is looked for in each word of the text, not across the spaces between
// them. A letter it has twice in a row has to be there twice at least. The text
// keeps its length, and is Latin-1.

#include "cl_censor.h"

#include <algorithm>
#include <cctype>
#include <cstring>
#include <vector>

namespace
{
    struct Letter {
        char   letter;
        size_t at; // in the text
    };

    // the same letter in a row
    struct Run {
        char   letter;
        size_t first; // of the letters
        size_t count;
    };
} // namespace

// the letter or digit a character stands for, 0 for none
static char ReadLetter(char c)
{
    static const char *const alike[] = {
        "a4@\xe0\xe1\xe2\xe3\xe4\xe5",
        "e3\xe8\xe9\xea\xeb",
        "i1!|\xec\xed\xee\xef",
        "o0\xf2\xf3\xf4\xf5\xf6\xf8",
        "u\xf9\xfa\xfb\xfc",
        "s5$",
        "t7+",
        "gq",
        "n\xf1",
        "c\xe7",
        "y\xfd\xff",
    };
    const unsigned char code = c;

    if (!c) {
        return 0;
    }
    if ((code >= 'A' && code <= 'Z') || (code >= 0xc0 && code <= 0xde)) {
        c += 'a' - 'A';
    }
    for (const char *letters : alike) {
        if (strchr(letters, c)) {
            return letters[0];
        }
    }
    return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') ? c : 0;
}

static std::vector<Run> ReadRuns(const std::vector<Letter>& letters)
{
    std::vector<Run> runs;

    for (size_t i = 0; i < letters.size(); i++) {
        if (runs.empty() || runs.back().letter != letters[i].letter) {
            runs.push_back({letters[i].letter, i, 0});
        }
        runs.back().count++;
    }
    return runs;
}

static std::vector<std::vector<Run>> ReadWords(const char *text)
{
    std::vector<std::vector<Run>> words;
    std::vector<Letter>           letters;

    for (;; text++) {
        if (*text && *text != ' ' && *text != ',') {
            if (const char letter = ReadLetter(*text)) {
                letters.push_back({letter, 0});
            }
            continue;
        }
        if (!letters.empty()) {
            words.push_back(ReadRuns(letters));
            letters.clear();
        }
        if (!*text) {
            return words;
        }
    }
}

static void StarOut(char *text, const std::vector<Letter>& letters, const std::vector<std::vector<Run>>& words)
{
    const std::vector<Run> runs = ReadRuns(letters);
    const auto             has  = [](const Run& run, const Run& wanted) {
        return run.letter == wanted.letter && run.count >= wanted.count;
    };

    for (const std::vector<Run>& word : words) {
        auto found = runs.begin();

        while ((found = std::search(found, runs.end(), word.begin(), word.end(), has)) != runs.end()) {
            const Run& last = found[word.size() - 1];

            for (size_t i = found->first; i < last.first + last.count; i++) {
                text[letters[i].at] = '*';
            }
            ++found;
        }
    }
}

void CL_Censor(char *text, size_t length, const char *words)
{
    const std::vector<std::vector<Run>> censored = ReadWords(words);
    std::vector<Letter>                 word, spelled; // the last words of one letter

    if (censored.empty()) {
        return;
    }
    for (size_t i = 0; i <= length; i++) {
        if (i == length || strchr(" \t\n", text[i])) {
            if (word.size() == 1) {
                spelled.push_back(word[0]);
            } else if (!word.empty()) {
                StarOut(text, spelled, censored);
                StarOut(text, word, censored);
                spelled.clear();
            }
            word.clear();
        } else if (text[i] == '^' && i + 1 < length && isalnum(static_cast<unsigned char>(text[i + 1]))) {
            i++;
        } else if (const char letter = ReadLetter(text[i])) {
            word.push_back({letter, i});
        }
    }
    StarOut(text, spelled, censored);
}
