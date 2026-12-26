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

// demo_writer.h: writes a demo to test with, as a server and a client would

#pragma once

#include "../../qcommon/q_shared.h"
#include "../../qcommon/qcommon.h"
#include "../../qcommon/bg_compat.h"
#include "../../fgame/bg_public.h"

#include <map>
#include <string>
#include <vector>

class DemoWriter
{
public:
    static constexpr int FRAME = 50; // msec between snapshots

    // of the next messages
    std::map<int, std::string>   configstrings;
    playerState_t                ps = {};
    std::map<int, entityState_t> entities;
    int                          flags = 0; // of the snapshots

    std::string data;

    void SetPlayer(int client, const std::string& name)
    {
        configstrings[CS_PLAYERS + client] = name.empty() ? "" : "\\name\\" + name + "\\team\\1";
    }

    // a player who stands there, upright
    entityState_t& AddPlayer(int client, int team, float x)
    {
        entityState_t& entity = entities[client];
        vec3_t         mins = {-15, -15, 0}, maxs = {15, 15, 94};

        MSG_GetNullEntityState(&entity);
        entity.number       = client;
        entity.netorigin[0] = x;
        entity.eFlags       = team;
        entity.solid        = BoundingBoxToInteger(mins, maxs);
        return entity;
    }

    void WriteGamestate(int clientNum)
    {
        msg_t msg = Begin();

        MSG_WriteByte(&msg, svc_gamestate);
        MSG_WriteLong(&msg, commandSequence);
        for (const auto& [number, value] : configstrings) {
            MSG_WriteByte(&msg, svc_configstring);
            MSG_WriteShort(&msg, CPT_DenormalizeConfigstring(number));
            MSG_WriteScrambledBigString(&msg, value.c_str());
        }
        MSG_WriteByte(&msg, svc_EOF);
        MSG_WriteLong(&msg, clientNum);
        MSG_WriteLong(&msg, 0); // checksum feed
        End(msg);
        hasLast = false;
    }

    // goes with the next snapshot
    void Command(const std::string& command) { commands.push_back(command); }

    void Print(const std::string& text) { Command("print \"" + text + "\n\""); }

    void Kill(const std::string& text) { Print(HUD_MESSAGE_CHAT_RED + text); }

    void Rename(int client, const std::string& name)
    {
        SetPlayer(client, name);
        Command("cs " + std::to_string(CS_PLAYERS + client) + " \"" + configstrings[CS_PLAYERS + client] + "\"");
    }

    // goes with the next snapshot too
    void Shoot(const vec3_t start, const vec3_t end)
    {
        shots.insert(shots.end(), start, start + 3);
        shots.insert(shots.end(), end, end + 3);
    }

    // a number of them, till time has passed
    void WriteSnapshots(int count)
    {
        for (int i = 0; i < count; i++) {
            WriteSnapshot();
        }
    }

    int Time() const { return time - START - FRAME; } // of the last one, in the demo

private:
    static constexpr int START = 5000;

    msg_t Begin()
    {
        msg_t msg;

        MSG_Init(&msg, buffer.data(), buffer.size());
        MSG_Bitstream(&msg);
        MSG_WriteLong(&msg, 0); // reliable acknowledge
        for (const std::string& command : commands) {
            MSG_WriteByte(&msg, svc_serverCommand);
            MSG_WriteLong(&msg, ++commandSequence);
            MSG_WriteString(&msg, command.c_str());
        }
        commands.clear();
        return msg;
    }

    void End(msg_t& msg)
    {
        MSG_WriteByte(&msg, svc_EOF);

        const int header[2] = {LittleLong(messageNum), LittleLong(static_cast<int>(msg.cursize))};
        data.append(reinterpret_cast<const char *>(header), sizeof(header));
        data.append(reinterpret_cast<const char *>(msg.data), msg.cursize);
        messageNum++;
    }

    static void WriteCoord(msg_t& msg, float coord)
    {
        const int sixteenths = static_cast<int>(fabsf(coord) * 16);

        MSG_WriteBits(&msg, coord < 0 ? sixteenths | 1 << 18 : sixteenths, 19);
    }

    void WriteSnapshot()
    {
        msg_t         msg = Begin();
        entityState_t null;

        MSG_GetNullEntityState(&null);
        MSG_WriteByte(&msg, svc_snapshot);
        MSG_WriteLong(&msg, time);
        MSG_WriteByte(&msg, 0); // time residual
        MSG_WriteByte(&msg, hasLast ? 1 : 0);
        MSG_WriteByte(&msg, flags);
        MSG_WriteByte(&msg, 0); // no areas
        MSG_WriteDeltaPlayerstate(&msg, hasLast ? &lastPs : nullptr, &ps, 0);

        std::map<int, entityState_t> old = hasLast ? lastEntities : std::map<int, entityState_t>();
        std::map<int, bool>          numbers;
        for (const auto& entry : old) {
            numbers[entry.first];
        }
        for (const auto& entry : entities) {
            numbers[entry.first];
        }
        for (const auto& [number, unused] : numbers) {
            const auto from = old.find(number);
            const auto to   = entities.find(number);

            MSG_WriteDeltaEntity(
                &msg,
                from == old.end() ? &null : &from->second,
                to == entities.end() ? nullptr : &to->second,
                from == old.end() ? qtrue : qfalse,
                0
            );
        }
        MSG_WriteEntityNum(&msg, ENTITYNUM_NONE);
        MSG_WriteBits(&msg, 0, 1); // no sounds

        if (!shots.empty()) {
            MSG_WriteByte(&msg, svc_cgameMessage);
            for (size_t i = 0; i < shots.size(); i += 6) {
                MSG_WriteBits(&msg, CGM6_BULLET_2, 6);
                for (size_t j = 0; j < 6; j++) {
                    WriteCoord(msg, shots[i + j]);
                }
                MSG_WriteBits(&msg, 0, 1);
                MSG_WriteBits(&msg, i + 6 < shots.size(), 1);
            }
            shots.clear();
        }
        End(msg);

        lastPs       = ps;
        lastEntities = entities;
        hasLast      = true;
        time += FRAME;
    }

    std::vector<byte>        buffer = std::vector<byte>(MAX_MSGLEN);
    std::vector<std::string> commands;
    std::vector<float>       shots;
    int                      messageNum      = 100;
    int                      commandSequence = 0;
    int                      time            = START;

    bool                         hasLast = false;
    playerState_t                lastPs  = {};
    std::map<int, entityState_t> lastEntities;
};
