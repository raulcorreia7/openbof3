#pragma once

#include <bof3/content.hpp>
#include <content/retail/addresses.hpp>
#include <foundation/base/bytes.hpp>

#include <bit>
#include <stdexcept>

namespace bof3::legacy {

// GAME + 0xbc08 indexes the area movement program directory with actor byte 16.
// Only lower self-contained paths. A branch, event or wait requires the scenario interpreter.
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
    for (const byte instruction : module.subspan(program)) {
        const auto op = std::to_integer<u32>(instruction);
        // GAME + 0x13b3c rewinds the program counter. + 0x14c38 holds the last pose.
        if (op == 0x0b || op == 0xff) {
            if (path.empty() || (op == 0x0b && p != npc.position)) return;
            npc.waypoints = std::move(path);
            npc.route_loops = op == 0x0b;
            npc.speed = static_cast<f32>(speed) * (30.0f / 32.0f);
            return;
        }
        if (op < 0x10 || op >= 0x50) return;
        const u32 steps = op & 7u;
        if (!steps) continue;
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
