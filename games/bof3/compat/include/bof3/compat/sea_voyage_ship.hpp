#pragma once

#include <bof3/types.hpp>

#include <cmath>

namespace bof3::compat {

// Outcome of SCENA10 (Sea / Gaist / Guild Dock), SCENA11 (Voyage / Shisu / Parch), and SCENA12 (Black Ship / Ammonite)
// step, arrive, and cell probes.
struct SeaShipTrigger {
    u32 scene = 0;
    u32 sub_step = 0;
    u32 set_flag = 0;
    u32 clear_flag = 0;
    u32 event_flag = 0;
    u32 script_var0 = 0;
    u32 warp_area = 0;
    f32 warp_x = 0.f;
    f32 warp_y = 0.f;
    bool blocks_step = false;
    bool script_active = false;

    constexpr bool operator==(const SeaShipTrigger&) const noexcept = default;
};

constexpr bool sea_flag(u64 flags, u32 bit) noexcept {
    return bit < 64u && ((flags >> bit) & 1u) != 0;
}

constexpr bool sea_to_fixed(f32 coord, i32& out) noexcept {
    if (!std::isfinite(coord) || coord < 0.f || coord >= 32768.f) return false;
    out = static_cast<i32>(coord * 65536.f);
    return true;
}

// Portable implementation of SCENA10 Scene_Scenario10TestStepTrigger.
constexpr SeaShipTrigger portable_sea_step(u32 area_id, u32 room, u32 facing, bool has_garr, f32 x, f32 y,
                                           u64 flags) noexcept {
    i32 fx = 0;
    i32 fy = 0;
    if (!sea_to_fixed(x, fx) || !sea_to_fixed(y, fy)) return {};
    const auto ix = static_cast<u32>(fx >> 16);
    const auto iy = static_cast<u32>(fy >> 16);
    constexpr i32 half = 0x8000;

    if (area_id == 75u && room == 1u && !sea_flag(flags, 0x10u) && fx <= (4 << 16) && (iy - 0x6bu) < 4u) {
        return {4u, 0x1eu, 0u, 0u, 0u, 0u, 0u, 0.f, 0.f, true, true};
    }
    if (area_id == 82u && room == 0u) {
        if ((iy - 0x3cu) < 5u && (ix - 0x22u) < 4u) {
            if (facing != 5u && facing != 6u && facing != 4u) {
                if (!has_garr) {
                    return {0u, 0u, 0u, 0u, 0u, 0x10u, 0u, 0.f, 0.f, true, true};
                }
                if (!sea_flag(flags, 0x3du) && !sea_flag(flags, 0x33u)) {
                    return {0xbu, 0x23u, 0x33u, 0u, 0u, 0u, 0u, 0.f, 0.f, true, true};
                }
            }
        }
        if (sea_flag(flags, 0x3du) && (iy - 0x23u) < 2u && fx == ((0x45 << 16) + half)) {
            return {0u, 0u, 7u, 0u, 0u, 0u, 0u, 0.f, 0.f, false, false};
        }
    }
    if (area_id == 120u) {
        if (room == 0u && fx == ((5 << 16) + half) && (iy - 0x11u) < 4u && !sea_flag(flags, 0x37u) && has_garr) {
            return {0xdu, 0u, 0x37u, 0u, 0u, 0u, 120u, 38.f, 113.f, true, true};
        }
        if (room == 5u && sea_flag(flags, 0x3bu) && !sea_flag(flags, 0x3cu) && fx == ((0x2b << 16) + half) &&
            (iy - 0x74u) < 2u) {
            return {0xdu, 0xau, 0u, 0u, 0u, 0u, 0u, 0.f, 0.f, true, true};
        }
    }
    if (area_id == 128u) {
        if (room == 0u && sea_flag(flags, 0xbu) && !sea_flag(flags, 0xeu) && fy == ((0x11 << 16) + half) &&
            (ix - 0x18u) < 5u && facing <= 2u) {
            return {4u, 0x14u, 0u, 0u, 0u, 0u, 0u, 0.f, 0.f, true, true};
        }
        if (room == 3u && sea_flag(flags, 0xcu) && fx == (0x52 << 16) && (iy - 7u) < 3u) {
            return {4u, 0u, 0u, 0xcu, 0u, 0u, 0u, 0.f, 0.f, true, true};
        }
    }
    return {};
}

// Portable implementation of SCENA10 Scene_Scenario10TestArriveTrigger.
constexpr SeaShipTrigger portable_sea_arrive(u32 area_id, u32 room, f32 x, f32 y, u64 flags) noexcept {
    i32 fx = 0;
    i32 fy = 0;
    if (!sea_to_fixed(x, fx) || !sea_to_fixed(y, fy)) return {};
    const auto ix = static_cast<u32>(fx >> 16);
    const auto iy = static_cast<i32>(fy >> 16);
    constexpr i32 half = 0x8000;

    if (area_id == 58u) {
        if (sea_flag(flags, 8u) && !sea_flag(flags, 9u) && fy >= (48 << 16) && (ix - 28u) < 5u) {
            return {0u, 0u, 9u, 0u, 67u, 10u, 0u, 0.f, 0.f, true, true};
        }
    }
    if (area_id == 105u && room == 0u && !sea_flag(flags, 53u) && iy >= 29) {
        return {12u, 0u, 0u, 0u, 0u, 0u, 0u, 0.f, 0.f, true, true};
    }
    if (area_id == 120u && room == 5u && sea_flag(flags, 59u) && !sea_flag(flags, 60u) && fy == ((116 << 16) + half) &&
        fx == (37 << 16)) {
        return {13u, 15u, 0u, 0u, 0u, 0u, 0u, 0.f, 0.f, false, true};
    }
    if (area_id == 128u) {
        if (!sea_flag(flags, 10u) && fy > (42 << 16) - 1 && (ix - 32u) < 5u) {
            return {3u, 0u, 0u, 0u, 0u, 0u, 0u, 0.f, 0.f, true, true};
        }
        if (sea_flag(flags, 11u) && !sea_flag(flags, 13u) && fy <= (55 << 16) && (ix - 31u) < 2u) {
            return {4u, 10u, 0u, 0u, 0u, 0u, 0u, 0.f, 0.f, true, true};
        }
    }
    return {};
}

// Portable implementation of SCENA11 Scene_Scenario11TestArriveTrigger.
constexpr SeaShipTrigger portable_voyage_arrive(u32 area_id, u32 facing, f32 x, f32 y, u64 flags) noexcept {
    i32 fx = 0;
    i32 fy = 0;
    if (!sea_to_fixed(x, fx) || !sea_to_fixed(y, fy)) return {};
    if (area_id == 121u && fx <= (22 << 16)) {
        if (!sea_flag(flags, 0u)) {
            const bool facing_sea = ((facing - 6u) < 2u) || (facing == 0u);
            return {1u, facing_sea ? 0u : 0x32u, 0u, 0u, 0u, 0u, 0u, 0.f, 0.f, true, true};
        }
        return {1u, 0x3cu, 0u, 0u, 0u, 0u, 0u, 0.f, 0.f, true, true};
    }
    return {};
}

// Portable implementation of SCENA12 Scene_Scenario12TestStepTrigger.
constexpr SeaShipTrigger portable_ship_step(u32 area_id, f32 x, f32 y, f32 z, u64 flags) noexcept {
    i32 fx = 0;
    i32 fy = 0;
    i32 fz = 0;
    if (!sea_to_fixed(x, fx) || !sea_to_fixed(y, fy) || !sea_to_fixed(z, fz)) return {};
    const auto iy = static_cast<u32>(fy >> 16);
    constexpr i32 half = 0x8000;

    if (area_id == 134u) {
        if (!sea_flag(flags, 1u)) {
            if (static_cast<u32>(fx - ((31 << 16) + half)) <= (1u << 16) &&
                static_cast<u32>(fy - ((36 << 16) + half)) <= ((2u << 16) + half)) {
                return {9u, 0xau, 1u, 0u, 0u, 0u, 0u, 0.f, 0.f, true, true};
            }
        } else if (fz <= (0x200 << 16) && static_cast<u32>(fx - (46 << 16)) <= ((1u << 16) + half) &&
                   static_cast<u32>(fy - (41 << 16)) <= (1u << 16)) {
            return {9u, 0x21u, 0u, 0u, 0u, 0u, 0u, 0.f, 0.f, true, true};
        }
    }
    if (area_id == 133u) {
        if (!sea_flag(flags, 0x19u) && static_cast<u32>(fx - (51 << 16)) <= ((1u << 16) + half) &&
            static_cast<u32>(fy - (41 << 16)) <= static_cast<u32>(half)) {
            return {4u, 0xau, 0u, 0u, 0u, 0u, 0u, 0.f, 0.f, true, true};
        }
    }
    if (area_id == 136u && sea_flag(flags, 0x25u) && !sea_flag(flags, 0x26u) && fx > (27 << 16) && (iy - 7u) < 5u) {
        return {5u, 0x1bu, 0u, 0u, 0u, 0u, 0u, 0.f, 0.f, true, true};
    }
    if (area_id == 188u && !sea_flag(flags, 0x2bu)) {
        if (static_cast<u32>(fx - (28 << 16)) <= ((1u << 16) + half) &&
            static_cast<u32>(fy - ((3 << 16) + half)) <= (1u << 16)) {
            return {7u, 5u, 0u, 0u, 0u, 0u, 0u, 0.f, 0.f, true, true};
        }
        if (static_cast<u32>(fx - (57 << 16)) <= ((1u << 16) + half) &&
            static_cast<u32>(fy - (71 << 16)) <= ((1u << 16) + half)) {
            return {7u, 5u, 0u, 0u, 0u, 0u, 0u, 0.f, 0.f, true, true};
        }
        if (static_cast<u32>(fx - ((54 << 16) + half)) <= static_cast<u32>(half) &&
            static_cast<u32>(fy - (63 << 16)) <= static_cast<u32>(half)) {
            return {7u, 0xau, 0u, 0u, 0u, 0u, 0u, 0.f, 0.f, true, true};
        }
    }
    return {};
}

// Portable implementation of SCENA12 Scene_Scenario12TestArriveTrigger.
constexpr SeaShipTrigger portable_ship_arrive(u32 area_id, f32 x, f32 y, u64 flags) noexcept {
    i32 fx = 0;
    i32 fy = 0;
    if (!sea_to_fixed(x, fx) || !sea_to_fixed(y, fy)) return {};
    if (area_id == 121u && sea_flag(flags, 0u) && fx <= (22 << 16)) {
        return {2u, 0x3cu, 0u, 0u, 0u, 0u, 0u, 0.f, 0.f, true, true};
    }
    return {};
}

// Portable implementation of SCENA12 Scene_Scenario12TestCellTrigger (Boost Console & Ship Switch).
constexpr SeaShipTrigger portable_ship_cell(u32 area_id, u32 leader_id, u32 cell_x, u32 cell_y, u64 flags) noexcept {
    if (area_id == 136u && cell_x == 9u && (cell_y == 89u || cell_y == 90u || cell_y == 91u)) {
        return {5u, leader_id == 5u ? 5u : 0u, 0u, 0u, 0u, 0u, 0u, 0.f, 0.f, true, true};
    }
    if (area_id == 188u && cell_x == 15u && cell_y == 59u && !sea_flag(flags, 42u)) {
        return {7u, 0u, 0u, 0u, 0u, 0u, 0u, 0.f, 0.f, true, true};
    }
    return {};
}

#ifdef COMPAT_NATIVE_SEA_VOYAGE_SHIP
extern "C" {
struct compat_sea_ship_result {
    u32 scene;
    u32 sub_step;
    u32 set_flag;
    u32 clear_flag;
    u32 event_flag;
    u32 script_var0;
    u32 warp_area;
    i32 warp_x;
    i32 warp_y;
    i32 blocks_step;
    i32 script_active;
};

struct compat_sea_ship_result compat_sea_step(u32 area_id, u32 room, u32 facing, i32 has_garr, i32 x, i32 y, u64 flags);
struct compat_sea_ship_result compat_sea_arrive(u32 area_id, u32 room, i32 x, i32 y, u64 flags);
struct compat_sea_ship_result compat_voyage_arrive(u32 area_id, u32 facing, i32 x, i32 y, u64 flags);
struct compat_sea_ship_result compat_ship_step(u32 area_id, i32 x, i32 y, i32 z, u64 flags);
struct compat_sea_ship_result compat_ship_arrive(u32 area_id, i32 x, i32 y, u64 flags);
struct compat_sea_ship_result compat_ship_cell(u32 area_id, u32 leader_id, u32 cell_x, u32 cell_y, u64 flags);
}

inline SeaShipTrigger to_sea_ship_trigger(const compat_sea_ship_result& raw) noexcept {
    return {raw.scene,
            raw.sub_step,
            raw.set_flag,
            raw.clear_flag,
            raw.event_flag,
            raw.script_var0,
            raw.warp_area,
            static_cast<f32>(raw.warp_x) / 65536.f,
            static_cast<f32>(raw.warp_y) / 65536.f,
            raw.blocks_step != 0,
            raw.script_active != 0};
}

inline SeaShipTrigger sea_step(u32 area_id, u32 room, u32 facing, bool has_garr, f32 x, f32 y, u64 flags) noexcept {
    i32 fx = 0;
    i32 fy = 0;
    if (!sea_to_fixed(x, fx) || !sea_to_fixed(y, fy)) return {};
    return to_sea_ship_trigger(compat_sea_step(area_id, room, facing, has_garr ? 1 : 0, fx, fy, flags));
}

inline SeaShipTrigger sea_arrive(u32 area_id, u32 room, f32 x, f32 y, u64 flags) noexcept {
    i32 fx = 0;
    i32 fy = 0;
    if (!sea_to_fixed(x, fx) || !sea_to_fixed(y, fy)) return {};
    return to_sea_ship_trigger(compat_sea_arrive(area_id, room, fx, fy, flags));
}

inline SeaShipTrigger voyage_arrive(u32 area_id, u32 facing, f32 x, f32 y, u64 flags) noexcept {
    i32 fx = 0;
    i32 fy = 0;
    if (!sea_to_fixed(x, fx) || !sea_to_fixed(y, fy)) return {};
    return to_sea_ship_trigger(compat_voyage_arrive(area_id, facing, fx, fy, flags));
}

inline SeaShipTrigger ship_step(u32 area_id, f32 x, f32 y, f32 z, u64 flags) noexcept {
    i32 fx = 0;
    i32 fy = 0;
    i32 fz = 0;
    if (!sea_to_fixed(x, fx) || !sea_to_fixed(y, fy) || !sea_to_fixed(z, fz)) return {};
    return to_sea_ship_trigger(compat_ship_step(area_id, fx, fy, fz, flags));
}

inline SeaShipTrigger ship_arrive(u32 area_id, f32 x, f32 y, u64 flags) noexcept {
    i32 fx = 0;
    i32 fy = 0;
    if (!sea_to_fixed(x, fx) || !sea_to_fixed(y, fy)) return {};
    return to_sea_ship_trigger(compat_ship_arrive(area_id, fx, fy, flags));
}

inline SeaShipTrigger ship_cell(u32 area_id, u32 leader_id, u32 cell_x, u32 cell_y, u64 flags) noexcept {
    return to_sea_ship_trigger(compat_ship_cell(area_id, leader_id, cell_x, cell_y, flags));
}
#else
constexpr SeaShipTrigger sea_step(u32 area_id, u32 room, u32 facing, bool has_garr, f32 x, f32 y, u64 flags) noexcept {
    return portable_sea_step(area_id, room, facing, has_garr, x, y, flags);
}
constexpr SeaShipTrigger sea_arrive(u32 area_id, u32 room, f32 x, f32 y, u64 flags) noexcept {
    return portable_sea_arrive(area_id, room, x, y, flags);
}
constexpr SeaShipTrigger voyage_arrive(u32 area_id, u32 facing, f32 x, f32 y, u64 flags) noexcept {
    return portable_voyage_arrive(area_id, facing, x, y, flags);
}
constexpr SeaShipTrigger ship_step(u32 area_id, f32 x, f32 y, f32 z, u64 flags) noexcept {
    return portable_ship_step(area_id, x, y, z, flags);
}
constexpr SeaShipTrigger ship_arrive(u32 area_id, f32 x, f32 y, u64 flags) noexcept {
    return portable_ship_arrive(area_id, x, y, flags);
}
constexpr SeaShipTrigger ship_cell(u32 area_id, u32 leader_id, u32 cell_x, u32 cell_y, u64 flags) noexcept {
    return portable_ship_cell(area_id, leader_id, cell_x, cell_y, flags);
}
#endif

} // namespace bof3::compat
