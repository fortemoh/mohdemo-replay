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

// demo_cache.h: the indexes the tool made, kept in a file
//
// Each is added at its end as it's made, so a tool stopped halfway loses only
// the one it was at. The last one of a demo counts.

#pragma once

#include "demo_index.h"

#include <cstdint>
#include <string>
#include <unordered_map>

// An index as bytes, without the messages of the kills and the shots, which
// neither the plan nor the app needs
std::string Demo_PackIndex(const DemoIndex& index);
DemoIndex   Demo_UnpackIndex(const std::string& packed);

// what tells that a demo changed
struct DemoStamp {
    int64_t size  = 0;
    int64_t mtime = 0; // nanoseconds
};

class DemoCache
{
public:
    // throws std::system_error when the file can't be read and written
    explicit DemoCache(const std::string& filePath);
    ~DemoCache();
    DemoCache(const DemoCache&)            = delete;
    DemoCache& operator=(const DemoCache&) = delete;

    // null when there's none, or the demo changed since
    const std::string *Find(const std::string& demo, const DemoStamp& stamp) const;
    // throws std::system_error when it can't be written; it's still found
    void Add(const std::string& demo, const DemoStamp& stamp, const std::string& packed);

private:
    struct Entry {
        DemoStamp   stamp;
        std::string packed;
    };

    void Read();

    std::string                            path;
#ifdef _WIN32
    void                                  *file; // HANDLE
#else
    int                                    file;
#endif
    std::unordered_map<std::string, Entry> entries; // by the demo's path
};
