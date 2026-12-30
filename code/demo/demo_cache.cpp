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

// demo_cache.cpp: the indexes the tool made, kept in a file

#include "demo_cache.h"
#include "demo_win.h"

#include <cerrno>
#include <cstring>
#include <fstream>
#include <system_error>

// the number changes with what an index has or how it's packed: those before are made again
static const std::string FILE_HEADER = "mohdemo index 5\n";

namespace
{
    // Numbers take 7 bits a byte, and times are told from the one before: most take one or two bytes
    class Packer
    {
    public:
        template<typename Value>
        void Number(Value& value)
        {
            // the sign last, so small ones are short either way
            const int64_t number = static_cast<int64_t>(value);
            uint64_t      rest   = (static_cast<uint64_t>(number) << 1) ^ static_cast<uint64_t>(number >> 63);

            for (; rest >= 0x80; rest >>= 7) {
                packed += static_cast<char>(rest | 0x80);
            }
            packed += static_cast<char>(rest);
        }

        void Time(int& time)
        {
            int64_t since = int64_t(time) - lastTime;

            Number(since);
            lastTime = time;
        }

        void Text(std::string& text)
        {
            size_t size = text.size();

            Number(size);
            packed += text;
        }

        template<typename Item>
        void Size(std::vector<Item>& items)
        {
            size_t size = items.size();

            Number(size);
        }

        std::string packed;

    private:
        int lastTime = 0;
    };

    class Unpacker
    {
    public:
        explicit Unpacker(const std::string& packed)
            : at(packed.data())
        {}

        template<typename Value>
        void Number(Value& value)
        {
            uint64_t rest  = 0;
            int      shift = 0;

            for (; *at & 0x80; shift += 7) {
                rest |= uint64_t(*at++ & 0x7f) << shift;
            }
            rest |= uint64_t(*at++) << shift;
            value = static_cast<Value>(static_cast<int64_t>((rest >> 1) ^ (0ULL - (rest & 1))));
        }

        void Time(int& time)
        {
            int64_t since;

            Number(since);
            time = lastTime = static_cast<int>(lastTime + since);
        }

        void Text(std::string& text)
        {
            size_t size;

            Number(size);
            text.assign(at, size);
            at += size;
        }

        template<typename Item>
        void Size(std::vector<Item>& items)
        {
            size_t size;

            Number(size);
            items.resize(size);
        }

    private:
        const char *at;
        int         lastTime = 0;
    };
} // namespace

template<typename Archive>
static void PackPlayer(Archive& archive, DemoPlayer& player)
{
    archive.Number(player.client);
    archive.Number(player.name);
}

// what's packed, for both ways
template<typename Archive>
static void PackFields(Archive& archive, DemoIndex& index)
{
    archive.Number(index.duration);
    archive.Text(index.serverInfo);
    archive.Size(index.names);
    for (std::string& name : index.names) {
        archive.Text(name);
    }
    PackPlayer(archive, index.recorder);

    archive.Size(index.levels);
    for (DemoLevel& level : index.levels) {
        archive.Time(level.time);
        archive.Text(level.map);
        archive.Number(level.realismTicks);
        archive.Number(level.defaultTicks);
    }

    archive.Size(index.watches);
    for (DemoWatch& watch : index.watches) {
        archive.Time(watch.time);
        PackPlayer(archive, watch.player);
        archive.Number(watch.followed);
    }

    archive.Size(index.rounds);
    for (DemoRound& round : index.rounds) {
        archive.Time(round.start);
        archive.Time(round.end);
    }

    archive.Size(index.kills);
    for (DemoKill& kill : index.kills) {
        archive.Time(kill.fightStart);
        archive.Time(kill.time);
        archive.Time(kill.fightEnd);
        archive.Number(kill.level);
        PackPlayer(archive, kill.killer);
        PackPlayer(archive, kill.victim);
        archive.Number(kill.weapon);
        archive.Number(kill.teamKill);
        archive.Number(kill.scope);
        archive.Number(kill.speed);
        archive.Number(kill.idle);
        archive.Number(kill.seen);
    }
}

std::string Demo_PackIndex(const DemoIndex& index)
{
    Packer packer;

    // only read, as the fields are listed once for both ways
    PackFields(packer, const_cast<DemoIndex&>(index));
    return packer.packed;
}

DemoIndex Demo_UnpackIndex(const std::string& packed)
{
    Unpacker  unpacker(packed);
    DemoIndex index;

    PackFields(unpacker, index);
    return index;
}

// before the demo's path and its index in the file
struct RecordHeader {
    uint32_t  pathSize;
    uint32_t  packedSize;
    DemoStamp stamp;
    uint64_t  checksum; // of both (FNV-1a)
};

static std::string ReadAll(const std::filesystem::path& file)
{
    std::string   data(std::filesystem::file_size(file), '\0');
    std::ifstream in(file, std::ios::binary);

    if (!in.read(data.data(), data.size())) {
        throw std::system_error(errno, std::generic_category(), Demo_PathToUtf8(file));
    }
    return data;
}

static uint64_t Checksum(const std::string& data)
{
    uint64_t sum = 0xcbf29ce484222325ULL;

    for (const char c : data) {
        sum = (sum ^ static_cast<uint8_t>(c)) * 0x100000001b3ULL;
    }

    return sum;
}

DemoCache::DemoCache(const std::filesystem::path& cacheFile)
    : file(cacheFile)
{
    Append(""); // makes it, or throws why it can't be written

    const std::string data  = ReadAll(file);
    size_t            whole = 0;
    RecordHeader      header;

    // up to where it's whole, and the rest is cut off
    if (!data.compare(0, FILE_HEADER.size(), FILE_HEADER)) {
        whole = FILE_HEADER.size();
        while (data.size() - whole >= sizeof(header)) {
            memcpy(&header, &data[whole], sizeof(header));

            const size_t begin = whole + sizeof(header);
            const size_t end   = begin + header.pathSize + header.packedSize;
            if (end > data.size() || Checksum(data.substr(begin, end - begin)) != header.checksum) {
                break;
            }
            entries[data.substr(begin, header.pathSize)] = {
                header.stamp, data.substr(begin + header.pathSize, header.packedSize)};
            whole = end;
        }
    }

    if (whole != data.size()) {
        std::filesystem::resize_file(file, whole);
    }
    if (!whole) {
        Append(FILE_HEADER);
    }
}

// adds data at the end of the file, all of it or none: a part would hide what's added after it
void DemoCache::Append(const std::string& data) const
{
    std::error_code ignored;
    const auto      size = std::filesystem::file_size(file, ignored);
    std::ofstream   out(file, std::ios::binary | std::ios::app);

    out << data;
    out.close();
    if (!out) {
        const int error = errno;

        std::filesystem::resize_file(file, size, ignored);
        throw std::system_error(error, std::generic_category(), Demo_PathToUtf8(file));
    }
}

void DemoCache::Add(const std::string& demo, const DemoStamp& stamp, const std::string& packed)
{
    const RecordHeader header = {static_cast<uint32_t>(demo.size()),
                                 static_cast<uint32_t>(packed.size()),
                                 stamp,
                                 Checksum(demo + packed)};
    std::string        record(reinterpret_cast<const char *>(&header), sizeof(header));

    record += demo + packed;
    entries[demo] = {stamp, packed};
    Append(record);
}

const std::string *DemoCache::Find(const std::string& demo, const DemoStamp& stamp) const
{
    const auto it = entries.find(demo);

    return it != entries.end() && it->second.stamp.size == stamp.size && it->second.stamp.mtime == stamp.mtime
             ? &it->second.packed
             : nullptr;
}
