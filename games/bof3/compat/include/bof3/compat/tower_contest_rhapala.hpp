#pragma once

#include <cmath>
#include <cstdint>

namespace bof3::compat {

struct MidgameTrigger {
    unsigned scene{};
    unsigned sub_step{};
    unsigned set_flag{};
    unsigned event_flag{};
    unsigned message_id{0xffffu};
    bool blocks_step{};
    bool script_active{};

    constexpr bool operator==(const MidgameTrigger&) const = default;
};

namespace detail_tcr {
constexpr std::int32_t to_coord(unsigned n) noexcept {
    return static_cast<std::int32_t>(n << 16u);
}
constexpr std::int32_t coord_half = 0x8000;
constexpr std::int32_t to_coord_half(unsigned n) noexcept {
    return to_coord(n) + coord_half;
}
constexpr std::uint32_t fix_int_u(std::int32_t v) noexcept {
    return static_cast<std::uint32_t>(v) >> 16u;
}
constexpr bool flag_set(std::uint64_t flags, unsigned bit) noexcept {
    return (flags & (std::uint64_t{1} << bit)) != 0;
}
constexpr std::uint32_t udiff(std::int32_t a, std::int32_t b) noexcept {
    return static_cast<std::uint32_t>(a - b);
}
} // namespace detail_tcr

// Exact fixed-point port of SCENA04 Scene_CheckTowerStep / Scene_CheckTowerFloor.
constexpr MidgameTrigger portable_tower_step_fixed(unsigned area, unsigned facing, std::int32_t x, std::int32_t y,
                                                   std::uint64_t flags) {
    using namespace detail_tcr;
    if (area != 40u) return {};
    const auto f = static_cast<std::uint8_t>(facing & 0xffu);
    const bool up_facing = static_cast<std::uint8_t>(f - 5u) >= 2u && f != 4u;
    if (!flag_set(flags, 2u)) {
        if ((fix_int_u(x) - 0x57u) < 4u && (fix_int_u(y) - 0x13u) < 3u && up_facing) {
            return {1u, 1u, 2u, 0u, 0xffffu, true, true};
        }
        return {};
    }
    if (!flag_set(flags, 3u)) {
        if ((fix_int_u(x) - 0x57u) < 4u && (fix_int_u(y) - 0x0bu) < 6u && up_facing) {
            return {1u, 0u, 0u, 0u, 2u, true, true};
        }
        if ((fix_int_u(y) - 0x18u) < 2u && x == to_coord_half(77)) {
            return {1u, 0u, 0u, 0u, 3u, true, true};
        }
        return {};
    }
    if (!flag_set(flags, 7u) && (fix_int_u(x) - 0x1fu) < 3u && y == to_coord_half(36)) {
        return {1u, 0u, 0u, 0u, 38u, true, true};
    }
    return {};
}

// Exact port of SCENA04 Scene_DispatchByPosition + g_ScenePositions + Scene_BeginRocketLaunch.
constexpr MidgameTrigger portable_tower_cell(unsigned area, unsigned cell_x, unsigned cell_y, unsigned facing) {
    const unsigned x = cell_x & 0xffu;
    const unsigned y = cell_y & 0xffu;
    if ((area & 0xffffu) == 48u && y == 6u && (x == 0x83u || x == 0x84u) && (facing & 0xffu) == 5u) {
        return {2u, 0u, 0u, 0u, 0xffffu, true, true};
    }
    return {};
}

// Exact fixed-point port of SCENA05 Scene_CheckContestStep.
constexpr MidgameTrigger portable_contest_step_fixed(unsigned area, std::int32_t x, std::int32_t y,
                                                     std::uint64_t flags) {
    using namespace detail_tcr;
    if (area == 49u) {
        if (flag_set(flags, 9u) && !flag_set(flags, 11u) && (x == to_coord(77) || x == to_coord_half(77)) &&
            udiff(y, to_coord(33)) <= static_cast<std::uint32_t>(to_coord_half(4))) {
            return {7u, 0u, 0u, 0u, 0xffffu, true, true};
        }
    }
    if (area == 52u) {
        if (!flag_set(flags, 5u)) {
            if (udiff(x, to_coord(147)) <= static_cast<std::uint32_t>(to_coord_half(1)) &&
                (y == to_coord(6) || y == to_coord_half(6))) {
                return {4u, 0u, 0u, 0u, 0xffffu, true, true};
            }
        } else if (!flag_set(flags, 9u) && udiff(x, to_coord(132)) <= static_cast<std::uint32_t>(to_coord_half(2)) &&
                   (y == to_coord(12) || y == to_coord_half(12) || y == to_coord(24) || y == to_coord_half(24))) {
            return {4u, 20u, 0u, 0u, 0xffffu, true, true};
        }
    }
    if (area == 67u && (y == to_coord(52) || y == to_coord_half(52)) &&
        udiff(x, to_coord(29)) <= static_cast<std::uint32_t>(to_coord_half(1))) {
        return {11u, 0u, 0u, 0u, 0xffffu, true, true};
    }
    if (area == 68u) {
        if (!flag_set(flags, 0u) && (y == to_coord(36) || y == to_coord_half(36)) &&
            udiff(x, to_coord(25)) <= static_cast<std::uint32_t>(to_coord_half(6))) {
            return {1u, 0u, 0u, 0u, 0xffffu, true, true};
        }
    }
    if (area == 78u && flag_set(flags, 61u)) {
        if (!flag_set(flags, 50u)) {
            if (x == to_coord_half(40) || x == to_coord(41)) {
                if (udiff(y, to_coord(126)) <= static_cast<std::uint32_t>(to_coord_half(3))) {
                    return {19u, 0u, 0u, 0u, 0xffffu, true, true};
                }
            } else if (x == to_coord(31) || x == to_coord_half(31)) {
                if (udiff(y, to_coord(113)) <= static_cast<std::uint32_t>(to_coord_half(1))) {
                    return {20u, 0u, 0u, 0u, 0xffffu, true, true};
                }
            }
        } else if ((x == to_coord(31) || x == to_coord_half(31)) &&
                   udiff(y, to_coord(113)) <= static_cast<std::uint32_t>(to_coord_half(1))) {
            return {22u, 0u, 0u, 0u, 0xffffu, true, true};
        }
    }
    return {};
}

// Exact port of SCENA05 Scene_CheckContestCell + g_SceneDumpCellTriggers + Scene_PullDumpLever/OpenDumpGate.
constexpr MidgameTrigger portable_contest_cell(unsigned area, unsigned cell_x, unsigned cell_y, unsigned facing,
                                               std::uint64_t flags) {
    using namespace detail_tcr;
    if ((area & 0xffffu) != 52u || (facing & 0xffu) != 7u) return {};
    const unsigned x = cell_x & 0xffu;
    const unsigned y = cell_y & 0xffu;
    if (x != 0x84u && x != 0x85u) return {};
    if (!flag_set(flags, 6u) || flag_set(flags, 9u)) return {};
    if (y == 0x10u) return {0u, 1u, 0u, 0x26u, 0xffffu, true, true};
    if (y == 0x13u) return {0u, 0x19u, 0u, 0x25u, 0xffffu, true, true};
    return {};
}

// Exact fixed-point port of SCENA06 Scene_CheckRhapalaStep.
constexpr MidgameTrigger portable_rhapala_step_fixed(unsigned area, std::int32_t x, std::int32_t y,
                                                     std::uint64_t flags) {
    using namespace detail_tcr;
    MidgameTrigger out{};
    if (area == 39u) {
        if ((x == to_coord(49) || x == to_coord_half(49)) &&
            udiff(y, to_coord(39)) <= static_cast<std::uint32_t>(to_coord_half(2))) {
            return {2u, 5u, 0u, 0u, 0xffffu, true, true};
        }
        if (flag_set(flags, 7u) && !flag_set(flags, 8u) && (y == to_coord(55) || y == to_coord_half(55)) &&
            udiff(x, to_coord(67)) <= static_cast<std::uint32_t>(to_coord_half(1))) {
            out.scene = 3u;
            out.sub_step = 0u;
            out.set_flag = 8u;
            out.script_active = true;
            return out;
        }
    }
    if (area == 57u && flag_set(flags, 16u) && !flag_set(flags, 17u) && (y == to_coord(82) || y == to_coord_half(82)) &&
        udiff(x, to_coord(39)) <= static_cast<std::uint32_t>(to_coord_half(11))) {
        return {5u, 0u, 0u, 0u, 0xffffu, true, true};
    }
    if (area == 67u && !flag_set(flags, 0u) && (y == to_coord(31) || y == to_coord_half(31)) &&
        udiff(x, to_coord(28)) <= static_cast<std::uint32_t>(to_coord_half(3))) {
        return {12u, 0u, 0u, 0u, 0xffffu, true, true};
    }
    if (area == 77u) {
        if (!flag_set(flags, 40u) && flag_set(flags, 39u) && (x == to_coord(48) || x == to_coord_half(49)) &&
            udiff(y, to_coord(4)) <= static_cast<std::uint32_t>(to_coord_half(5))) {
            return {14u, 0u, 0u, 0u, 0xffffu, true, true};
        }
        if (!flag_set(flags, 42u) && flag_set(flags, 39u) && (x == to_coord_half(27) || x == to_coord(28)) &&
            udiff(y, to_coord(4)) <= static_cast<std::uint32_t>(to_coord_half(5))) {
            return {14u, 20u, 0u, 0u, 0xffffu, true, true};
        }
    }
    if (area == 94u) {
        if (flag_set(flags, 13u) && !flag_set(flags, 14u) && (x == to_coord(67) || x == to_coord_half(67)) &&
            udiff(y, to_coord(50)) <= static_cast<std::uint32_t>(to_coord_half(2))) {
            return {4u, 10u, 0u, 0u, 0xffffu, true, true};
        }
        if (!flag_set(flags, 30u)) {
            if ((x == to_coord_half(27) || x == to_coord(28)) &&
                udiff(y, to_coord(61)) <= static_cast<std::uint32_t>(to_coord_half(2))) {
                return {4u, 30u, 0u, 0u, 0xffffu, true, true};
            }
        } else if (!flag_set(flags, 36u) && (x == to_coord_half(27) || x == to_coord(28)) &&
                   udiff(y, to_coord(61)) <= static_cast<std::uint32_t>(to_coord_half(2))) {
            return {10u, 5u, 0u, 0u, 0xffffu, true, true};
        }
    }
    return out;
}

// Exact port of SCENA06 Scene_CheckRhapalaCell + g_SceneRhapalaCells + FlameChrysm/Generator/Beacon hooks.
constexpr MidgameTrigger portable_rhapala_cell(unsigned area, unsigned cell_x, unsigned cell_y, unsigned facing,
                                               std::uint64_t flags, std::uint64_t event_flags, bool has_flame_chrysm) {
    using namespace detail_tcr;
    if ((area & 0xffffu) != 77u || (facing & 0xffu) != 1u) return {};
    const unsigned x = cell_x & 0xffu;
    const unsigned y = cell_y & 0xffu;
    if (y == 0x34u && (x == 0x5du || x == 0x5eu)) {
        return {0xbu, has_flame_chrysm ? 5u : 0u, 0u, 0u, 0xffffu, true, true};
    }
    if (y == 0x2eu && (x == 0x5du || x == 0x5eu)) {
        if (!flag_set(flags, 39u)) return {0xdu, 0u, 0u, 0u, 0xffffu, true, true};
        return {0u, 0u, 0u, 0u, 0xffffu, true, false};
    }
    if (y == 0x06u && (x == 0x74u || x == 0x75u)) {
        if (!flag_set(flags, 0x27u) || !flag_set(event_flags, 5u) || !flag_set(event_flags, 6u)) {
            return {15u, 0u, 0u, 0u, 0xffffu, true, true};
        }
        if (!flag_set(flags, 0x2cu)) return {15u, 5u, 0u, 0u, 0xffffu, true, true};
        return {15u, 30u, 0u, 0u, 0xffffu, true, true};
    }
    return {};
}

constexpr MidgameTrigger portable_tower_step(unsigned area, unsigned facing, float x, float y, std::uint64_t flags) {
    if (!std::isfinite(x) || !std::isfinite(y) || x < 0.f || y < 0.f || x >= 32768.f || y >= 32768.f) return {};
    return portable_tower_step_fixed(area, facing, static_cast<std::int32_t>(x * 65536.f),
                                     static_cast<std::int32_t>(y * 65536.f), flags);
}

constexpr MidgameTrigger portable_contest_step(unsigned area, float x, float y, std::uint64_t flags) {
    if (!std::isfinite(x) || !std::isfinite(y) || x < 0.f || y < 0.f || x >= 32768.f || y >= 32768.f) return {};
    return portable_contest_step_fixed(area, static_cast<std::int32_t>(x * 65536.f),
                                       static_cast<std::int32_t>(y * 65536.f), flags);
}

constexpr MidgameTrigger portable_rhapala_step(unsigned area, float x, float y, std::uint64_t flags) {
    if (!std::isfinite(x) || !std::isfinite(y) || x < 0.f || y < 0.f || x >= 32768.f || y >= 32768.f) return {};
    return portable_rhapala_step_fixed(area, static_cast<std::int32_t>(x * 65536.f),
                                       static_cast<std::int32_t>(y * 65536.f), flags);
}

#ifdef COMPAT_NATIVE_TOWER_CONTEST_RHAPALA
struct NativeMidgameResult {
    unsigned scene;
    unsigned sub_step;
    unsigned set_flag;
    unsigned event_flag;
    unsigned message_id;
    unsigned blocked;
    unsigned script_active;
};

extern "C" NativeMidgameResult compat_tower_step(unsigned area, unsigned facing, std::int32_t x, std::int32_t y,
                                                 std::uint64_t flags);
extern "C" NativeMidgameResult compat_tower_cell(unsigned area, unsigned cell_x, unsigned cell_y, unsigned facing);
extern "C" NativeMidgameResult compat_contest_step(unsigned area, std::int32_t x, std::int32_t y, std::uint64_t flags);
extern "C" NativeMidgameResult compat_contest_cell(unsigned area, unsigned cell_x, unsigned cell_y, unsigned facing,
                                                   std::uint64_t flags);
extern "C" NativeMidgameResult compat_rhapala_step(unsigned area, std::int32_t x, std::int32_t y, std::uint64_t flags);
extern "C" NativeMidgameResult compat_rhapala_cell(unsigned area, unsigned cell_x, unsigned cell_y, unsigned facing,
                                                   std::uint64_t flags, std::uint64_t event_flags,
                                                   unsigned has_flame_chrysm);

inline MidgameTrigger unpack_midgame(const NativeMidgameResult& r) noexcept {
    return {r.scene, r.sub_step, r.set_flag, r.event_flag, r.message_id, r.blocked != 0, r.script_active != 0};
}

inline MidgameTrigger tower_step(unsigned area, unsigned facing, float x, float y, std::uint64_t flags) {
    if (!std::isfinite(x) || !std::isfinite(y) || x < 0.f || y < 0.f || x >= 32768.f || y >= 32768.f) return {};
    return unpack_midgame(compat_tower_step(area, facing, static_cast<std::int32_t>(x * 65536.f),
                                            static_cast<std::int32_t>(y * 65536.f), flags));
}

inline MidgameTrigger tower_cell(unsigned area, unsigned cell_x, unsigned cell_y, unsigned facing) {
    return unpack_midgame(compat_tower_cell(area, cell_x, cell_y, facing));
}

inline MidgameTrigger contest_step(unsigned area, float x, float y, std::uint64_t flags) {
    if (!std::isfinite(x) || !std::isfinite(y) || x < 0.f || y < 0.f || x >= 32768.f || y >= 32768.f) return {};
    return unpack_midgame(compat_contest_step(area, static_cast<std::int32_t>(x * 65536.f),
                                              static_cast<std::int32_t>(y * 65536.f), flags));
}

inline MidgameTrigger contest_cell(unsigned area, unsigned cell_x, unsigned cell_y, unsigned facing,
                                   std::uint64_t flags) {
    return unpack_midgame(compat_contest_cell(area, cell_x, cell_y, facing, flags));
}

inline MidgameTrigger rhapala_step(unsigned area, float x, float y, std::uint64_t flags) {
    if (!std::isfinite(x) || !std::isfinite(y) || x < 0.f || y < 0.f || x >= 32768.f || y >= 32768.f) return {};
    return unpack_midgame(compat_rhapala_step(area, static_cast<std::int32_t>(x * 65536.f),
                                              static_cast<std::int32_t>(y * 65536.f), flags));
}

inline MidgameTrigger rhapala_cell(unsigned area, unsigned cell_x, unsigned cell_y, unsigned facing,
                                   std::uint64_t flags, std::uint64_t event_flags, bool has_flame_chrysm) {
    return unpack_midgame(
        compat_rhapala_cell(area, cell_x, cell_y, facing, flags, event_flags, has_flame_chrysm ? 1u : 0u));
}
#else
inline constexpr auto tower_step = portable_tower_step;
inline constexpr auto tower_cell = portable_tower_cell;
inline constexpr auto contest_step = portable_contest_step;
inline constexpr auto contest_cell = portable_contest_cell;
inline constexpr auto rhapala_step = portable_rhapala_step;
inline constexpr auto rhapala_cell = portable_rhapala_cell;
#endif

} // namespace bof3::compat
