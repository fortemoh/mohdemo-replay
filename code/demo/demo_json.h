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

// demo_json.h: writes JSON

#pragma once

#include <cstdint>
#include <cstdio>
#include <string>

// an object, a member after the other
class JsonObject
{
public:
    JsonObject& Json(const char *key, const std::string& value)
    {
        text += (text.empty() ? "\"" : ",\"") + std::string(key) + "\":" + value;
        return *this;
    }

    JsonObject& Number(const char *key, int64_t value) { return Json(key, std::to_string(value)); }

    JsonObject& Flag(const char *key, bool value) { return Json(key, value ? "true" : "false"); }

    // text of a demo, in Latin-1
    JsonObject& Text(const char *key, const std::string& value) { return Json(key, Quote(value, true)); }

    // a file's path or a message about it, as the system has it
    JsonObject& Path(const char *key, const std::string& value) { return Json(key, Quote(value, false)); }

    std::string End() const { return "{" + text + "}"; }

    static std::string Quote(const std::string& value, bool isLatin1)
    {
        std::string quoted = "\"";

        for (const char c : value) {
            const auto code = static_cast<unsigned char>(c);

            if (code < 0x20) {
                char escape[8];

                snprintf(escape, sizeof(escape), "\\u%04x", code);
                quoted += escape;
            } else if (isLatin1 && code >= 0x80) {
                quoted += static_cast<char>(0xc0 | code >> 6);
                quoted += static_cast<char>(0x80 | (code & 0x3f));
            } else {
                if (c == '"' || c == '\\') {
                    quoted += '\\';
                }
                quoted += c;
            }
        }

        return quoted + "\"";
    }

private:
    std::string text;
};

template<typename Items, typename Function>
std::string JsonList(const Items& items, Function toJson)
{
    std::string list;

    for (const auto& item : items) {
        if (!list.empty()) {
            list += ',';
        }
        list += toJson(item);
    }

    return "[" + list + "]";
}
