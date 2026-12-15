#pragma once

#include <bof3/content.hpp>
#include <content/retail/addresses.hpp>
#include <foundation/base/bytes.hpp>

#include <bit>
#include <stdexcept>

namespace bof3::legacy {

// GAME + 0xbc08 indexes the area movement program directory with actor byte 16.
// Lowers self-contained patrol, pacing, and one-shot routes; scripts with branches or scene calls stay deferred.
inline void decode_route(Placement& npc, ByteSpan row, ByteSpan module, ByteSpan header, ByteSpan executable) {
    using foundation::base::load_le;
    const auto family = std::to_integer<u32>(row[0]) >> 4u;
    if (family == 1 || family > 4 || row[11] == byte{}) return;
    const auto directory = load_le<u32>(header.data() + 16);
    if (!directory) return;
    constexpr u32 base = content::retail::usa_addresses.modules[6];
    const usize entry = static_cast<usize>(directory - base) + 4 * std::to_integer<usize>(row[16]);
    if (entry + 4 > module.size()) return;
    const usize program = load_le<u32>(module.data() + entry) - base;
    if (program >= module.size()) return;

    // GAME + 0x163a8 reads the USA executable's speed and direction tables.
    // 16 movement ticks per half tile, doubled for the two foreshortened diagonals.
    constexpr usize speeds = 0xebbd4;
    constexpr usize directions = 0xebac0;
    const usize speed_index = speeds + std::to_integer<usize>(row[11]);
    if (speed_index >= executable.size()) throw std::runtime_error("truncated NPC speed table");
    const auto speed = std::to_integer<u32>(executable[speed_index]);
    if (!speed) return;

    Vec2 p = npc.position;
    std::vector<Vec2> path;
    u32 pause_ticks = 0;
    u32 pause_stops = 0;
    bool in_pause_run = false;
    bool saw_turn_or_wait = false;

    const auto commit = [&](bool loops) {
        if (path.empty() || (loops && p != npc.position)) return;
        npc.waypoints = std::move(path);
        npc.route_loops = loops;
        npc.speed = static_cast<f32>(speed) * (30.0f / 32.0f);
        if (saw_turn_or_wait) {
            npc.paces = true;
            npc.pause_seconds =
                pause_stops > 0u ? static_cast<f32>(pause_ticks) / (30.0f * static_cast<f32>(pause_stops)) : 0.25f;
        }
    };

    const auto stream = module.subspan(program);
    for (usize pc = 0; pc < stream.size();) {
        const auto op = std::to_integer<u32>(stream[pc]);
        // GAME + 0x13b3c rewinds the program counter (0x0b); 0xff/0xe5 hold the terminal pose.
        if (op == 0x0bu || op == 0xffu || op == 0xe5u) {
            commit(op == 0x0bu);
            return;
        }
        // Label marker (0x0a) carries one metadata byte with no movement side effect.
        if (op == 0x0au) {
            if (pc + 1u >= stream.size()) return;
            pc += 2u;
            continue;
        }
        // Route wait opcodes (0x50..0x5f) store arrival pause ticks in the low nibble.
        if (op >= 0x50u && op <= 0x5fu) {
            const u32 ticks = op & 0xfu;
            if (ticks > 0u) {
                if (!in_pause_run) {
                    ++pause_stops;
                    in_pause_run = true;
                }
                pause_ticks += ticks;
                saw_turn_or_wait = true;
            }
            ++pc;
            continue;
        }
        // Single-byte facing selectors (0x60..0x66) and turn-to-party (0xce) rotate without stepping.
        if ((op >= 0x60u && op <= 0x66u) || op == 0xceu) {
            saw_turn_or_wait = true;
            ++pc;
            continue;
        }
        // Explicit facing turn (0xc8) consumes facing and direction operands.
        if (op == 0xc8u) {
            if (pc + 2u >= stream.size()) return;
            saw_turn_or_wait = true;
            pc += 3u;
            continue;
        }
        if (op < 0x10u || op >= 0x50u) return;
        const u32 steps = op & 7u;
        ++pc;
        if (!steps) {
            saw_turn_or_wait = true;
            continue;
        }
        in_pause_run = false;
        const auto direction = (op - 0x10u) >> 3u;
        const auto* delta = executable.data() + directions + 8 * direction;
        const i32 ticks = (direction == 2 || direction == 6) ? 32 : 16;
        const auto axis = [&](usize offset) {
            const auto displacement = std::bit_cast<i32>(load_le<u32>(delta + offset));
            return static_cast<f32>(displacement) * static_cast<f32>(ticks) / 65536.0f;
        };
        p += Vec2{axis(0), axis(4)} * static_cast<f32>(steps);
        path.push_back(p);
    }
}

} // namespace bof3::legacy
