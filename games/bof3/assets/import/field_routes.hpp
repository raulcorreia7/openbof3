#pragma once

#include <bof3/assets/formats/addresses.hpp>
#include <bof3/assets/schema/content.hpp>
#include <engine/core/bytes.hpp>

#include <bit>
#include <stdexcept>

namespace bof3::assets::import {

namespace internal {

struct RouteDecoderState {
    Vec2 pos{};
    std::vector<Vec2> path;
    u32 pause_ticks = 0;
    u32 pause_stops = 0;
    bool in_pause_run = false;
    bool saw_turn_or_wait = false;
};

inline constexpr u32 kRouteOpLabel = 0x0au;
inline constexpr u32 kRouteOpLoop = 0x0bu;
inline constexpr u32 kRouteOpMoveMin = 0x10u;
inline constexpr u32 kRouteOpWaitMin = 0x50u;
inline constexpr u32 kRouteOpWaitMax = 0x5fu;
inline constexpr u32 kRouteOpFaceMin = 0x60u;
inline constexpr u32 kRouteOpFaceMax = 0x66u;
inline constexpr u32 kRouteOpTurn = 0xc8u;
inline constexpr u32 kRouteOpTurnParty = 0xceu;
inline constexpr u32 kRouteOpHold = 0xe5u;
inline constexpr u32 kRouteOpEnd = 0xffu;
inline constexpr usize kRouteTurnBytes = 3u;
inline constexpr usize kDirectionEntryBytes = 8u;
inline constexpr usize kDirectionYOffset = 4u;
inline constexpr f32 kFixedPointScale = 65536.0f;
inline constexpr f32 kRouteTicksPerSecond = 30.0f;
inline constexpr f32 kRouteSpeedDivisor = 32.0f;
inline constexpr f32 kDefaultPauseSeconds = 0.25f;
inline constexpr u32 kMaxRouteFamily = 4u;
inline constexpr usize kActorSpeedByteOffset = 11u;
inline constexpr usize kRouteDirectoryEntryBytes = 4u;

inline bool StepRouteNonMove(ByteSpan stream, usize& pc, u32 op, RouteDecoderState& state) noexcept {
    // Label marker (0x0a) carries one metadata byte with no movement side effect.
    if (op == kRouteOpLabel) {
        if (pc + 1u >= stream.size()) return false;
        pc += 2u;
        return true;
    }
    // Route wait opcodes (0x50..0x5f) store arrival pause ticks in the low nibble.
    if (op >= kRouteOpWaitMin && op <= kRouteOpWaitMax) {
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
    if ((op >= kRouteOpFaceMin && op <= kRouteOpFaceMax) || op == kRouteOpTurnParty) {
        state.saw_turn_or_wait = true;
        ++pc;
        return true;
    }
    // Explicit facing turn (0xc8) consumes facing and direction operands.
    if (op == kRouteOpTurn) {
        if (pc + 2u >= stream.size()) return false;
        state.saw_turn_or_wait = true;
        pc += kRouteTurnBytes;
        return true;
    }
    return false;
}

inline void StepRouteMove(ByteSpan executable, usize directions_offset, u32 op, RouteDecoderState& state) noexcept {
    const u32 steps = op & 7u;
    if (!steps) {
        state.saw_turn_or_wait = true;
        return;
    }
    state.in_pause_run = false;
    const auto direction = (op - kRouteOpMoveMin) >> 3u;
    const auto* delta = executable.data() + directions_offset + kDirectionEntryBytes * direction;
    const i32 ticks = (direction == 2u || direction == 6u) ? 32 : 16;
    const auto axis = [&](usize offset) {
        const auto displacement = std::bit_cast<i32>(core::LoadLe<u32>(delta + offset));
        return static_cast<f32>(displacement) * static_cast<f32>(ticks) / kFixedPointScale;
    };
    state.pos += Vec2{axis(0u), axis(kDirectionYOffset)} * static_cast<f32>(steps);
    state.path.push_back(state.pos);
}

inline void CommitRoute(Placement& npc, u32 speed, bool loops, RouteDecoderState& state) {
    if (state.path.empty() || (loops && state.pos != npc.position)) return;
    npc.waypoints = std::move(state.path);
    npc.route_loops = loops;
    npc.speed = static_cast<f32>(speed) * (kRouteTicksPerSecond / kRouteSpeedDivisor);
    if (state.saw_turn_or_wait) {
        npc.paces = true;
        npc.pause_seconds = state.pause_stops > 0u ? static_cast<f32>(state.pause_ticks) /
                                                         (kRouteTicksPerSecond * static_cast<f32>(state.pause_stops))
                                                   : kDefaultPauseSeconds;
    }
}

inline Opt<usize> ResolveRouteProgram(ByteSpan row, ByteSpan module, ByteSpan header) noexcept {
    using core::LoadLe;
    const auto family = std::to_integer<u32>(row[0]) >> 4u;
    if (family == 1u || family > kMaxRouteFamily || row[kActorSpeedByteOffset] == byte{}) return std::nullopt;
    const auto directory = LoadLe<u32>(header.data() + 16u);
    if (!directory) return std::nullopt;
    constexpr u32 kBase = bof3::assets::formats::kUsaAddresses.modules[6];
    const usize entry =
        static_cast<usize>(directory - kBase) + kRouteDirectoryEntryBytes * std::to_integer<usize>(row[16]);
    if (entry + kRouteDirectoryEntryBytes > module.size()) return std::nullopt;
    const usize program = LoadLe<u32>(module.data() + entry) - kBase;
    if (program >= module.size()) return std::nullopt;
    return program;
}

} // namespace internal

// GAME + 0xbc08 indexes the area movement program directory with actor byte 16.
// Lowers self-contained patrol, pacing, and one-shot routes; scripts with branches or scene calls stay deferred.
inline void DecodeRoute(Placement& npc, ByteSpan row, ByteSpan module, ByteSpan header, ByteSpan executable) {
    const auto program = internal::ResolveRouteProgram(row, module, header);
    if (!program) return;

    // GAME + 0x163a8 reads the USA executable's speed and direction tables.
    // 16 movement ticks per half tile, doubled for the two foreshortened diagonals.
    constexpr usize kSpeedsOffset = 0xebbd4u;
    constexpr usize kDirectionsOffset = 0xebac0u;
    const usize speed_index = kSpeedsOffset + std::to_integer<usize>(row[internal::kActorSpeedByteOffset]);
    if (speed_index >= executable.size()) throw std::runtime_error("truncated NPC speed table");
    const auto speed = std::to_integer<u32>(executable[speed_index]);
    if (!speed) return;

    internal::RouteDecoderState state{};
    state.pos = npc.position;
    const auto stream = module.subspan(*program);
    for (usize pc = 0; pc < stream.size();) {
        const auto op = std::to_integer<u32>(stream[pc]);
        // GAME + 0x13b3c rewinds the program counter (0x0b); 0xff/0xe5 hold the terminal pose.
        if (op == internal::kRouteOpLoop || op == internal::kRouteOpEnd || op == internal::kRouteOpHold) {
            internal::CommitRoute(npc, speed, op == internal::kRouteOpLoop, state);
            return;
        }
        if (internal::StepRouteNonMove(stream, pc, op, state)) continue;
        if (op < internal::kRouteOpMoveMin || op >= internal::kRouteOpWaitMin) return;
        ++pc;
        internal::StepRouteMove(executable, kDirectionsOffset, op, state);
    }
}

} // namespace bof3::assets::import
