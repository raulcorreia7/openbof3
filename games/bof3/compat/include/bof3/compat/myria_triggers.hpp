#pragma once

#include <bof3/compat/dragnier_triggers.hpp>

namespace bof3::compat {

namespace detail {

constexpr bool myria_all_friends(u64 flags) noexcept {
    return endgame_flag(flags, 12u) && endgame_flag(flags, 13u) && endgame_flag(flags, 14u) &&
           endgame_flag(flags, 15u) && endgame_flag(flags, 16u);
}

constexpr EndgameTrigger myria_area174_arrive(i32 fx, i32 fy, u32 ix, u32 iy, u64 flags) noexcept {
    if (!endgame_flag(flags, 2u)) {
        if (fx > 4456447 && (iy - 3u) < 2u) return {3u, 0x14u, 0u, 0xffu, 0u, false, true};
        return {};
    }
    if (!endgame_flag(flags, 4u)) {
        if (fx <= 5439488 && (iy - 0x2eu) < 3u) return {3u, 0x1eu, 0u, 0xffu, 0u, false, true};
        return {};
    }
    if (!endgame_flag(flags, 5u)) {
        if (fy <= 3801088 && (ix - 0x23u) < 4u) return {3u, 0x28u, 0u, 0xffu, 0u, false, true};
        return {};
    }
    if (fx == 3211264 && (iy - 0x27u) < 2u) {
        return {5u, myria_all_friends(flags) ? 5u : 0u, 0u, 0xffu, 0u, false, true};
    }
    return {};
}

} // namespace detail

// Portable implementation of SCENA15 Scene_Scenario15TestStepTrigger.
constexpr EndgameTrigger portable_myria_step(u32 area_id, u32 room, bool station_event_81, f32 x, f32 y,
                                             u64 flags) noexcept {
    i32 fx = 0;
    i32 fy = 0;
    if (!endgame_to_fixed(x, fx) || !endgame_to_fixed(y, fy)) return {};
    const auto ix = static_cast<i32>(fx >> 16);
    const auto iy = static_cast<u32>(fy >> 16);

    if (area_id == 173u) {
        if (room == 1u && !endgame_flag(flags, 1u) && fy > (71 << 16)) {
            return {3u, 15u, 0u, 0xffu, 0u, false, true};
        }
        if (room == 2u && !station_event_81 && ix >= 45 && (iy - 120u) < 8u) {
            return {3u, 0u, 0u, 0xffu, 0u, false, true};
        }
    }
    if (area_id == 174u && room == 0u && fx == ((65 << 16) + detail::kEndgameHalf) && (iy - 34u) < 3u) {
        return {4u, 0u, 0u, 0xffu, 0u, true, true};
    }
    return {};
}

// Portable implementation of SCENA15 Scene_Scenario15TestArriveTrigger.
constexpr EndgameTrigger portable_myria_arrive(u32 area_id, f32 x, f32 y, u64 flags) noexcept {
    i32 fx = 0;
    i32 fy = 0;
    if (!endgame_to_fixed(x, fx) || !endgame_to_fixed(y, fy)) return {};
    const auto ix = static_cast<u32>(fx >> 16);
    const auto iy = static_cast<u32>(fy >> 16);

    if (area_id == 174u) return detail::myria_area174_arrive(fx, fy, ix, iy, flags);
    return {};
}

} // namespace bof3::compat
