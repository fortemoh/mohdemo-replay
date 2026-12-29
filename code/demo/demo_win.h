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

// demo_win.h: shared UTF-8 path and Windows command-line helpers for demo tools and video recording

#pragma once

#include <filesystem>
#include <string>

#ifdef _WIN32
#    ifndef WIN32_LEAN_AND_MEAN
#        define WIN32_LEAN_AND_MEAN
#    endif
#    ifndef NOMINMAX
#        define NOMINMAX
#    endif
#    include <windows.h>

inline std::wstring Demo_Utf8ToWide(const std::string& text)
{
    if (text.empty()) {
        return {};
    }
    UINT cp  = CP_UTF8;
    int  len = MultiByteToWideChar(cp, MB_ERR_INVALID_CHARS, text.data(), static_cast<int>(text.size()), NULL, 0);
    if (len <= 0) {
        cp  = CP_ACP;
        len = MultiByteToWideChar(cp, 0, text.data(), static_cast<int>(text.size()), NULL, 0);
    }
    if (len <= 0) {
        return {};
    }
    std::wstring wide(len, L'\0');
    MultiByteToWideChar(
        cp, cp == CP_UTF8 ? MB_ERR_INVALID_CHARS : 0, text.data(), static_cast<int>(text.size()), &wide[0], len
    );
    return wide;
}

inline std::string Demo_WideToUtf8(const std::wstring& wide)
{
    if (wide.empty()) {
        return {};
    }
    const int len = WideCharToMultiByte(CP_UTF8, 0, wide.data(), static_cast<int>(wide.size()), NULL, 0, NULL, NULL);
    if (len <= 0) {
        return {};
    }
    std::string text(len, '\0');
    WideCharToMultiByte(CP_UTF8, 0, wide.data(), static_cast<int>(wide.size()), &text[0], len, NULL, NULL);
    return text;
}

inline std::wstring Demo_QuoteWinArg(const std::wstring& arg)
{
    if (!arg.empty() && arg.find_first_of(L" \t\n\v\"") == std::wstring::npos) {
        return arg;
    }
    std::wstring out     = L"\"";
    size_t       slashes = 0;
    for (wchar_t ch : arg) {
        if (ch == L'\\') {
            slashes++;
        } else if (ch == L'"') {
            out.append(slashes * 2 + 1, L'\\');
            out.push_back(L'"');
            slashes = 0;
        } else {
            out.append(slashes, L'\\');
            out.push_back(ch);
            slashes = 0;
        }
    }
    out.append(slashes * 2, L'\\');
    out.push_back(L'"');
    return out;
}

inline std::filesystem::path Demo_PathFromUtf8(const std::string& text)
{
    return std::filesystem::path(Demo_Utf8ToWide(text));
}

inline std::string Demo_PathToUtf8(const std::filesystem::path& path)
{
    return Demo_WideToUtf8(path.wstring());
}

inline std::string Demo_RelativeToUtf8(const std::filesystem::path& path)
{
    return Demo_WideToUtf8(path.generic_wstring());
}
#else
inline std::filesystem::path Demo_PathFromUtf8(const std::string& text)
{
    return std::filesystem::path(text);
}

inline std::string Demo_PathToUtf8(const std::filesystem::path& path)
{
    return path.string();
}

inline std::string Demo_RelativeToUtf8(const std::filesystem::path& path)
{
    return path.string();
}
#endif
