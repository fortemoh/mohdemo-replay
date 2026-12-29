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

#include <algorithm>
#include <cerrno>
#include <cstring>
#include <system_error>

#ifdef _WIN32
#    ifndef WIN32_LEAN_AND_MEAN
#        define WIN32_LEAN_AND_MEAN
#    endif
#    ifndef NOMINMAX
#        define NOMINMAX
#    endif
#    include <windows.h>
#else
#    include <fcntl.h>
#    include <sys/file.h>
#    include <unistd.h>
#endif

// the number changes with what an index has or how it's packed: those before are made again
static const std::string FILE_HEADER = "mohdemo index 3\n";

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
    archive.Number(index.truncated);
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
        archive.Text(round.result);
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

static uint64_t Checksum(const std::string& data)
{
    uint64_t sum = 0xcbf29ce484222325ULL;

    for (const char c : data) {
        sum = (sum ^ static_cast<uint8_t>(c)) * 0x100000001b3ULL;
    }

    return sum;
}

#ifdef _WIN32

static std::wstring Utf8ToWide(const std::string& text)
{
    if (text.empty()) {
        return {};
    }
    const int len = MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), NULL, 0);
    if (len <= 0) {
        return {};
    }
    std::wstring wide(len, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), &wide[0], len);
    return wide;
}

static void Check(bool ok, const std::string& path)
{
    if (!ok) {
        throw std::system_error(static_cast<int>(GetLastError()), std::system_category(), path);
    }
}

// another tool may be at the file
class FileLock
{
public:
    explicit FileLock(void *toLock)
        : file(static_cast<HANDLE>(toLock))
    {
        OVERLAPPED ov = {};
        LockFileEx(file, LOCKFILE_EXCLUSIVE_LOCK, 0, MAXDWORD, MAXDWORD, &ov);
    }

    ~FileLock()
    {
        OVERLAPPED ov = {};
        UnlockFileEx(file, 0, MAXDWORD, MAXDWORD, &ov);
    }

private:
    HANDLE file;
};

static void *OpenCacheFile(const std::string& path)
{
    HANDLE file = CreateFileW(
        Utf8ToWide(path).c_str(),
        GENERIC_READ | GENERIC_WRITE,
        FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
        NULL,
        OPEN_ALWAYS,
        FILE_ATTRIBUTE_NORMAL,
        NULL
    );
    Check(file != INVALID_HANDLE_VALUE, path);
    return file;
}

static void CloseCacheFile(void *file)
{
    if (file != INVALID_HANDLE_VALUE) {
        CloseHandle(static_cast<HANDLE>(file));
    }
}

static bool WriteAll(HANDLE file, const char *data, size_t size)
{
    for (size_t done = 0; done < size;) {
        const DWORD chunk   = static_cast<DWORD>(std::min<size_t>(size - done, 0x40000000));
        DWORD       written = 0;
        if (!WriteFile(file, data + done, chunk, &written, NULL) || !written) {
            return false;
        }
        done += written;
    }
    return true;
}

static bool TruncateAt(HANDLE file, int64_t offset)
{
    LARGE_INTEGER pos;
    pos.QuadPart = offset;
    return SetFilePointerEx(file, pos, NULL, FILE_BEGIN) && SetEndOfFile(file);
}

static std::string ReadWholeFile(void *handle, const std::string& path)
{
    HANDLE        file   = static_cast<HANDLE>(handle);
    LARGE_INTEGER liSize = {}, zero = {};
    Check(GetFileSizeEx(file, &liSize), path);
    Check(SetFilePointerEx(file, zero, NULL, FILE_BEGIN), path);

    std::string data(static_cast<size_t>(liSize.QuadPart), '\0');
    for (size_t read = 0; read < data.size();) {
        const DWORD chunk = static_cast<DWORD>(std::min<size_t>(data.size() - read, 0x40000000));
        DWORD       got   = 0;
        Check(ReadFile(file, &data[read], chunk, &got, NULL) && got > 0, path);
        read += got;
    }
    return data;
}

static void TruncateFile(void *handle, size_t size, const std::string& path)
{
    Check(TruncateAt(static_cast<HANDLE>(handle), static_cast<int64_t>(size)), path);
}

static void WriteHeader(void *handle, const std::string& header, const std::string& path)
{
    HANDLE        file = static_cast<HANDLE>(handle);
    LARGE_INTEGER zero = {};
    Check(SetFilePointerEx(file, zero, NULL, FILE_BEGIN), path);
    Check(WriteAll(file, header.data(), header.size()), path);
}

static void AppendRecord(void *handle, const std::string& record, const std::string& path)
{
    HANDLE        file = static_cast<HANDLE>(handle);
    LARGE_INTEGER zero = {}, endPos = {};
    Check(SetFilePointerEx(file, zero, &endPos, FILE_END), path);
    if (!WriteAll(file, record.data(), record.size())) {
        const DWORD err = GetLastError();
        Check(TruncateAt(file, endPos.QuadPart), path);
        throw std::system_error(static_cast<int>(err), std::system_category(), path);
    }
}

#else

static void Check(bool ok, const std::string& path)
{
    if (!ok) {
        throw std::system_error(errno, std::generic_category(), path);
    }
}

// another tool may be at the file
class FileLock
{
public:
    explicit FileLock(int toLock)
        : file(toLock)
    {
        flock(file, LOCK_EX);
    }

    ~FileLock() { flock(file, LOCK_UN); }

private:
    int file;
};

static int OpenCacheFile(const std::string& path)
{
    const int file = open(path.c_str(), O_RDWR | O_CREAT | O_APPEND, 0644);
    Check(file >= 0, path);
    return file;
}

static void CloseCacheFile(int file)
{
    close(file);
}

static std::string ReadWholeFile(int file, const std::string& path)
{
    const off_t size = lseek(file, 0, SEEK_END);
    Check(size >= 0, path);

    std::string data(static_cast<size_t>(size), '\0');
    for (size_t read = 0; read < data.size();) {
        const ssize_t got = pread(file, &data[read], data.size() - read, static_cast<off_t>(read));
        Check(got > 0, path);
        read += static_cast<size_t>(got);
    }
    return data;
}

static void TruncateFile(int file, size_t size, const std::string& path)
{
    Check(!ftruncate(file, static_cast<off_t>(size)), path);
}

static void WriteHeader(int file, const std::string& header, const std::string& path)
{
    Check(write(file, header.data(), header.size()) == static_cast<ssize_t>(header.size()), path);
}

static void AppendRecord(int file, const std::string& record, const std::string& path)
{
    const off_t   size    = lseek(file, 0, SEEK_END);
    const ssize_t written = write(file, record.data(), record.size());
    if (written != static_cast<ssize_t>(record.size())) {
        // a part of it would hide those added after it
        const int error = written < 0 ? errno : ENOSPC;
        Check(!ftruncate(file, size), path);
        throw std::system_error(error, std::generic_category(), path);
    }
}

#endif

DemoCache::DemoCache(const std::string& filePath)
    : path(filePath)
    , file(OpenCacheFile(filePath))
{
    Read();
}

DemoCache::~DemoCache()
{
    CloseCacheFile(file);
}

// up to where it's whole, and the rest is cut off
void DemoCache::Read()
{
    const FileLock    lock(file);
    const std::string data  = ReadWholeFile(file, path);
    size_t            whole = 0;
    RecordHeader      header;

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

    // cutting nothing off would still have the system write it all out as it's closed
    if (whole != data.size()) {
        TruncateFile(file, whole, path);
    }
    if (!whole) {
        WriteHeader(file, FILE_HEADER, path);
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

    const FileLock lock(file);
    AppendRecord(file, record, path);
}

const std::string *DemoCache::Find(const std::string& demo, const DemoStamp& stamp) const
{
    const auto it = entries.find(demo);

    return it != entries.end() && it->second.stamp.size == stamp.size && it->second.stamp.mtime == stamp.mtime
             ? &it->second.packed
             : nullptr;
}
