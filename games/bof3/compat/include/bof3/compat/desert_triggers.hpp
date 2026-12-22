#pragma once

#include <bof3/compat/dragnier_triggers.hpp>

namespace bof3::compat {

namespace detail {

constexpr EndgameTrigger desert_area141_room0(i32 fx, u32 iy, u64 flags) noexcept {
    if (!endgame_flag(flags, 21u)) {
        if (fx < ((79 << 16) + kEndgameHalf) && (iy - 7u) < 8u) return {7u, 0u, 0u, 0xffu, 0u, false, true};
        return {};
    }
    if (!endgame_flag(flags, 22u)) {
        if (fx < ((73 << 16) + kEndgameHalf) && (iy - 9u) < 4u) return {7u, 1u, 0u, 0xffu, 0u, false, true};
        return {};
    }
    if (!endgame_flag(flags, 23u) && fx < ((64 << 16) + kEndgameHalf) && (iy - 9u) < 4u) {
        return {7u, 2u, 0u, 0xffu, 0u, false, true};
    }
    return {};
}

constexpr EndgameTrigger desert_area141_room1(bool dream_event_7a, i32 fx, u32 iy, u64 flags) noexcept {
    if (!dream_event_7a) return {};
    if (!endgame_flag(flags, 25u)) {
        if (fx < ((57 << 16) + kEndgameHalf) && (iy - 0x31u) < 4u) return {7u, 3u, 0u, 0xffu, 0u, false, true};
        return {};
    }
    if (!endgame_flag(flags, 26u) && fx < ((45 << 16) + kEndgameHalf) && (iy - 0x31u) < 4u) {
        return {7u, 4u, 0u, 0xffu, 0u, false, true};
    }
    return {};
}

constexpr EndgameTrigger desert_area142(u32 room, i32 fx, i32 fy, u32 ix, u32 iy, u64 flags) noexcept {
    if (room == 1u && !endgame_flag(flags, 28u) && fy < ((29 << 16) + kEndgameHalf) && (ix - 0x13u) < 4u) {
        return {7u, 5u, 0u, 0xffu, 0u, false, true};
    }
    if (room == 3u && !endgame_flag(flags, 31u) && fx < ((44 << 16) + kEndgameHalf) && (iy - 0x26u) < 4u) {
        return {7u, 10u, 0u, 0xffu, 0u, false, true};
    }
    return {};
}

constexpr EndgameTrigger desert_area191_arrive(u32 room, u32 ix, u32 iy, u64 flags) noexcept {
    if (room == 0u && (ix - 0x1du) < 5u && (iy - 0x14u) < 2u && endgame_flag(flags, 8u) && !endgame_flag(flags, 9u)) {
        return {2u, 0x1du, 0u, 0xffu, 0u, true, true};
    }
    return {};
}

constexpr EndgameTrigger desert_outer_arrive(u32 area_id, u32 room, i32 fx, u32 ix, u32 iy, u64 flags) noexcept {
    if (area_id == 148u && room == 0u && !endgame_flag(flags, 17u) && iy == 0x1cu && (ix - 0x12u) < 3u) {
        return {4u, 10u, 0u, 0xffu, 0u, true, true};
    }
    if (area_id == 172u && room == 0u && !endgame_flag(flags, 19u) && fx < ((11 << 16) + kEndgameHalf) &&
        (iy - 0x3fu) < 2u) {
        return {6u, 10u, 0u, 0xffu, 0u, false, true};
    }
    if (area_id == 191u) return desert_area191_arrive(room, ix, iy, flags);
    return {};
}

} // namespace detail

// Portable implementation of SCENA14 Scene_Scenario14TestStepTrigger.
constexpr EndgameTrigger portable_desert_step(u32 area_id, u32 room, bool on_oasis_sand_cell, f32 x, f32 y,
                                              u64 flags) noexcept {
    i32 fx = 0;
    i32 fy = 0;
    if (!endgame_to_fixed(x, fx) || !endgame_to_fixed(y, fy)) return {};
    const auto iy = static_cast<u32>(fy >> 16);

    if (area_id == 148u && room == 4u && !endgame_flag(flags, 0x10u) && fx == 0x738000 && (iy - 0x36u) < 2u) {
        return {4u, 0u, 0u, 0xffu, 0u, true, true};
    }
    if (area_id == 191u && endgame_flag(flags, 5u) && on_oasis_sand_cell) {
        return {2u, 20u, 0u, 0xffu, 0u, true, true};
    }
    return {};
}

// Portable implementation of SCENA14 Scene_Scenario14TestArriveTrigger.
constexpr EndgameTrigger portable_desert_arrive(u32 area_id, u32 room, bool dream_event_7a, f32 x, f32 y,
                                                u64 flags) noexcept {
    i32 fx = 0;
    i32 fy = 0;
    if (!endgame_to_fixed(x, fx) || !endgame_to_fixed(y, fy)) return {};
    const auto ix = static_cast<u32>(fx >> 16);
    const auto iy = static_cast<u32>(fy >> 16);

    if (area_id == 141u) {
        if (room == 0u) return detail::desert_area141_room0(fx, iy, flags);
        if (room == 1u) return detail::desert_area141_room1(dream_event_7a, fx, iy, flags);
        return {};
    }
    if (area_id == 142u) return detail::desert_area142(room, fx, fy, ix, iy, flags);
    return detail::desert_outer_arrive(area_id, room, fx, ix, iy, flags);
}

} // namespace bof3::compat
