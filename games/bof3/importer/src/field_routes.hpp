#pragma once

#include <bof3/content.hpp>
#include <bof3/content/retail/addresses.hpp>
#include <engine/base/bytes.hpp>

#include <bit>
#include <stdexcept>

namespace bof3::importer {

namespace detail {

struct RouteDecoderState {
    Vec2 pos{};
    std::vector<Vec2> path;
    u32 pause_ticks = 0;
    u32 pause_stops = 0;
    bool in_pause_run = false;
    bool saw_turn_or_wait = false;
};

inline bool step_route_non_move(ByteSpan stream, usize& pc, u32 op, RouteDecoderState& state) noexcept {
    // Label marker (0x0a) carries one metadata byte with no movement side effect.
    if (op == 0x0au) {
        if (pc + 1u >= stream.size()) return false;
        pc += 2u;
        return true;
    }
    // Route wait opcodes (0x50..0x5f) store arrival pause ticks in the low nibble.
    if (op >= 0x50u && op <= 0x5fu) {
        const u32 ticks = op & 0xfu;
        if (ticks > 0u) {
            if (!state.in_pause_run) {
                ++state.pause_stops;
                state.in_pause_run = true;
            }
            state.pause_ticks += ticks;
            state.saw_turn_or_wait = true;
        }
        ++pc;
        return true;
    }
    // Single-byte facing selectors (0x60..0x66) and turn-to-party (0xce) rotate without stepping.
    if ((op >= 0x60u && op <= 0x66u) || op == 0xceu) {
        state.saw_turn_or_wait = true;
        ++pc;
        return true;
    }
    // Explicit facing turn (0xc8) consumes facing and direction operands.
    if (op == 0xc8u) {
        if (pc + 2u >= stream.size()) return false;
        state.saw_turn_or_wait = true;
        pc += 3u;
        return true;
    }
    return false;
}

inline void step_route_move(ByteSpan executable, usize directions_offset, u32 op, RouteDecoderState& state) noexcept {
    const u32 steps = op & 7u;
    if (!steps) {
        state.saw_turn_or_wait = true;
        return;
    }
    state.in_pause_run = false;
    const auto direction = (op - 0x10u) >> 3u;
    const auto* delta = executable.data() + directions_offset + 8u * direction;
    const i32 ticks = (direction == 2u || direction == 6u) ? 32 : 16;
    const auto axis = [&](usize offset) {
        const auto displacement = std::bit_cast<i32>(core::load_le<u32>(delta + offset));
        return static_cast<f32>(displacement) * static_cast<f32>(ticks) / 65536.0f;
    };
    state.pos += Vec2{axis(0u), axis(4u)} * static_cast<f32>(steps);
    state.path.push_back(state.pos);
}

inline void commit_route(Placement& npc, u32 speed, bool loops, RouteDecoderState& state) {
    if (state.path.empty() || (loops && state.pos != npc.position)) return;
    npc.waypoints = std::move(state.path);
    npc.route_loops = loops;
    npc.speed = static_cast<f32>(speed) * (30.0f / 32.0f);
    if (state.saw_turn_or_wait) {
        npc.paces = true;
        npc.pause_seconds = state.pause_stops > 0u
                                ? static_cast<f32>(state.pause_ticks) / (30.0f * static_cast<f32>(state.pause_stops))
                                : 0.25f;
    }
}

inline Opt<usize> resolve_route_program(ByteSpan row, ByteSpan module, ByteSpan header) noexcept {
    using core::load_le;
    const auto family = std::to_integer<u32>(row[0]) >> 4u;
    if (family == 1u || family > 4u || row[11] == byte{}) return std::nullopt;
    const auto directory = load_le<u32>(header.data() + 16u);
    if (!directory) return std::nullopt;
    constexpr u32 kBase = bof3::retail::usa_addresses.modules[6];
    const usize entry = static_cast<usize>(directory - kBase) + 4u * std::to_integer<usize>(row[16]);
    if (entry + 4u > module.size()) return std::nullopt;
    const usize program = load_le<u32>(module.data() + entry) - kBase;
    if (program >= module.size()) return std::nullopt;
    return program;
}

} // namespace detail

// GAME + 0xbc08 indexes the area movement program directory with actor byte 16.
// Lowers self-contained patrol, pacing, and one-shot routes; scripts with branches or scene calls stay deferred.
inline void decode_route(Placement& npc, ByteSpan row, ByteSpan module, ByteSpan header, ByteSpan executable) {
    const auto program = detail::resolve_route_program(row, module, header);
    if (!program) return;

    // GAME + 0x163a8 reads the USA executable's speed and direction tables.
    // 16 movement ticks per half tile, doubled for the two foreshortened diagonals.
    constexpr usize kSpeedsOffset = 0xebbd4u;
    constexpr usize kDirectionsOffset = 0xebac0u;
    const usize speed_index = kSpeedsOffset + std::to_integer<usize>(row[11]);
    if (speed_index >= executable.size()) throw std::runtime_error("truncated NPC speed table");
    const auto speed = std::to_integer<u32>(executable[speed_index]);
    if (!speed) return;

    detail::RouteDecoderState state{};
    state.pos = npc.position;
    const auto stream = module.subspan(*program);
    for (usize pc = 0; pc < stream.size();) {
        const auto op = std::to_integer<u32>(stream[pc]);
        // GAME + 0x13b3c rewinds the program counter (0x0b); 0xff/0xe5 hold the terminal pose.
        if (op == 0x0bu || op == 0xffu || op == 0xe5u) {
            detail::commit_route(npc, speed, op == 0x0bu, state);
            return;
        }
        if (detail::step_route_non_move(stream, pc, op, state)) continue;
        if (op < 0x10u || op >= 0x50u) return;
        ++pc;
        detail::step_route_move(executable, kDirectionsOffset, op, state);
    }
}

} // namespace bof3::importer
