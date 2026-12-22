#pragma once

#include <bof3/types.hpp>

#include <cmath>

namespace bof3::compat {

// Outcome of SCENA13 (Kombinat / Colony / Dragnier / Elder), SCENA14 (Desert of Death / Caer Xhan / Eden / Teepo),
// and SCENA15 (Myria Station / Visions / Myria Final Battle) step and arrive probes.
struct EndgameTrigger {
    u32 scene = 0;
    u32 sub_step = 0;
    u32 set_flag = 0;
    u32 setup_party = 0xff;
    u32 script_var0 = 0;
    bool blocks_step = false;
    bool script_active = false;

    constexpr bool operator==(const EndgameTrigger&) const noexcept = default;
};

constexpr bool endgame_flag(u64 flags, u32 bit) noexcept {
    return bit < 64u && ((flags >> bit) & 1u) != 0;
}

constexpr bool endgame_to_fixed(f32 coord, i32& out) noexcept {
    if (!std::isfinite(coord) || coord < 0.f || coord >= 32768.f) return false;
    out = static_cast<i32>(coord * 65536.f);
    return true;
}

namespace detail {

constexpr i32 kEndgameHalf = 0x8000;

constexpr EndgameTrigger dragnier_area86(u32 room, i32 fx, u32 iy, u64 flags) noexcept {
    if (room == 1u && !endgame_flag(flags, 14u) && fx == ((66 << 16) + kEndgameHalf) && (iy - 58u) < 2u) {
        return {4u, 20u, 0u, 0xffu, 0u, true, true};
    }
    return {};
}

constexpr EndgameTrigger dragnier_area112(u32 room, u32 facing, u32 ix, u32 iy, u64 flags) noexcept {
    if (room == 4u && !endgame_flag(flags, 15u) && (ix - 54u) < 3u && (iy - 50u) < 4u && facing != 0u &&
        (facing - 6u) >= 2u) {
        return {4u, 0u, 0u, 0xffu, 0u, true, true};
    }
    return {};
}

constexpr EndgameTrigger dragnier_early_areas(u32 area_id, u32 room, u32 facing, i32 fx, u32 ix, u32 iy,
                                              u64 flags) noexcept {
    if (area_id == 86u) return dragnier_area86(room, fx, iy, flags);
    if (area_id == 112u) return dragnier_area112(room, facing, ix, iy, flags);
    if (area_id == 127u && room == 0u && fx == ((3 << 16) + kEndgameHalf) && (iy - 6u) < 3u) {
        return {0u, 0u, 6u, 0xffu, 0u, false, false};
    }
    return {};
}

constexpr EndgameTrigger dragnier_area143(u32 room, i32 fx, u32 iy, u64 flags) noexcept {
    if (room == 0u) {
        if (!endgame_flag(flags, 20u) && fx == ((59 << 16) + kEndgameHalf) && (iy - 31u) < 4u) {
            return {6u, 20u, 0u, 0xffu, 0u, true, true};
        }
        if (endgame_flag(flags, 29u) && !endgame_flag(flags, 30u) && fx == ((59 << 16) + kEndgameHalf) &&
            (iy - 31u) < 4u) {
            return {8u, 5u, 0u, 0xffu, 0u, true, true};
        }
    }
    if (room == 1u && !endgame_flag(flags, 17u) && fx == ((66 << 16) + kEndgameHalf) && (iy - 100u) < 3u) {
        return {6u, 0u, 0u, 0xffu, 0u, true, true};
    }
    return {};
}

constexpr u32 dragnier_area144_setup(u32 leader_id, u64 flags) noexcept {
    if (!endgame_flag(flags, 0x18u)) return leader_id == 2u ? 1u : 0xffu;
    if (!endgame_flag(flags, 0x19u)) {
        if (leader_id == 8u) return 4u;
        if (leader_id == 5u) return 3u;
        return 2u;
    }
    if (!endgame_flag(flags, 0x1au)) return leader_id != 7u ? 5u : 0xffu;
    return leader_id == 7u ? 8u : 0xffu;
}

constexpr EndgameTrigger dragnier_area144(u32 room, u32 facing, u32 leader_id, u32 ix, u32 iy, u64 flags) noexcept {
    if (room != 2u || ix != 0x25u || (iy - 0x1du) >= 2u) return {};
    const auto f_diff = static_cast<u8>(facing - 6u);
    if ((f_diff >= 2u && facing != 0u) || endgame_flag(flags, 0x1bu)) return {};
    return {0u, 0u, 0u, dragnier_area144_setup(leader_id, flags), 1u, true, true};
}

constexpr EndgameTrigger dragnier_area145(u32 facing, bool colony_event_45, u32 ix, u32 iy, u64 flags) noexcept {
    if (colony_event_45 && !endgame_flag(flags, 11u) && (ix - 10u) < 2u && (iy - 98u) < 3u &&
        (facing == 0u || (facing - 6u) < 2u)) {
        return {3u, 20u, 0u, 9u, 0u, true, false};
    }
    return {};
}

constexpr EndgameTrigger dragnier_late_areas(u32 area_id, u32 room, u32 facing, bool colony_event_45, i32 fx, u32 ix,
                                             u32 iy, u64 flags) noexcept {
    if (area_id == 145u) return dragnier_area145(facing, colony_event_45, ix, iy, flags);
    if (area_id == 151u && fx == ((20 << 16) + kEndgameHalf) && (iy - 18u) < 9u) {
        return {8u, 4u, 0u, 0xffu, 0u, true, true};
    }
    if (area_id == 155u && room == 0u && !endgame_flag(flags, 2u) && fx == ((2 << 16) + kEndgameHalf) &&
        (iy - 48u) < 2u) {
        return {2u, 0u, 0u, 0xffu, 0u, true, true};
    }
    return {};
}

} // namespace detail

// Portable implementation of SCENA13 Scene_Scenario13TestStepTrigger.
constexpr EndgameTrigger portable_dragnier_step(u32 area_id, u32 room, u32 facing, u32 leader_id, bool colony_event_45,
                                                f32 x, f32 y, u64 flags) noexcept {
    i32 fx = 0;
    i32 fy = 0;
    if (!endgame_to_fixed(x, fx) || !endgame_to_fixed(y, fy)) return {};
    const auto ix = static_cast<u32>(fx >> 16);
    const auto iy = static_cast<u32>(fy >> 16);

    if (area_id == 143u) return detail::dragnier_area143(room, fx, iy, flags);
    if (area_id == 144u) return detail::dragnier_area144(room, facing, leader_id, ix, iy, flags);
    if (area_id == 86u || area_id == 112u || area_id == 127u) {
        return detail::dragnier_early_areas(area_id, room, facing, fx, ix, iy, flags);
    }
    return detail::dragnier_late_areas(area_id, room, facing, colony_event_45, fx, ix, iy, flags);
}

// Portable implementation of SCENA13 Scene_Scenario13TestArriveTrigger.
constexpr EndgameTrigger portable_dragnier_arrive(u32 area_id, u32 room, f32 x, f32 y, u64 flags) noexcept {
    i32 fx = 0;
    i32 fy = 0;
    if (!endgame_to_fixed(x, fx) || !endgame_to_fixed(y, fy)) return {};
    const auto ix = static_cast<u32>(fx >> 16);
    const auto iy = static_cast<u32>(fy >> 16);

    if (area_id == 143u && room == 0u && endgame_flag(flags, 0x1cu) && !endgame_flag(flags, 0x1du) && ix == 0x2eu &&
        (iy - 0x1fu) < 4u) {
        return {8u, 0u, 0u, 0xffu, 0u, true, true};
    }
    if (area_id == 145u && room == 5u && !endgame_flag(flags, 0xau) && (ix - 0x40u) < 2u && iy == 0x6au) {
        return {0u, 0u, 0xau, 0xffu, 0u, false, false};
    }
    return {};
}

} // namespace bof3::compat
