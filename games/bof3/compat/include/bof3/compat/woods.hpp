#pragma once

#include <cmath>
#include <cstdint>

namespace bof3::compat {

struct WoodsTrigger {
    unsigned scene{};
    unsigned sub_step{};
    unsigned warp_area{};
    float warp_x{};
    float warp_y{};
    unsigned warp_facing{};
    unsigned set_flag{};
    bool blocks_step{};
    bool script_active{};

    constexpr bool operator==(const WoodsTrigger&) const = default;
};

namespace detail {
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
} // namespace detail

// Exact fixed-point port of SCENA01 Scene_StartPositionEvent (0x801fda6c).
// Evaluates area-specific movement triggers against 16.16 fixed-point coordinates
// and the 64-bit chapter-local g_SceneFlags bitmask.
constexpr WoodsTrigger portable_woods_step_fixed(unsigned area, std::int32_t x, std::int32_t y, std::uint64_t flags) {
    using detail::coord_half;
    using detail::fix_int_u;
    using detail::flag_set;
    using detail::to_coord;
    using detail::to_coord_half;

    const auto udiff = [](std::int32_t a, std::int32_t b) noexcept { return static_cast<std::uint32_t>(a - b); };

    if (area == 10 && !flag_set(flags, 28) && x == to_coord_half(105) && (fix_int_u(y) - 6u) < 2u) {
        return {20, 0, 0, 0.f, 0.f, 0, 0, true, true};
    }
    if (area == 7 && !flag_set(flags, 27)) {
        if ((x == to_coord(1) || x == coord_half) &&
            udiff(y, to_coord(19)) <= static_cast<std::uint32_t>(to_coord_half(2))) {
            return {11, 10, 0, 0.f, 0.f, 0, 0, true, true};
        }
        if (udiff(x, to_coord(21)) <= static_cast<std::uint32_t>(to_coord_half(1)) &&
            (y == to_coord(1) || y == coord_half)) {
            return {11, 10, 0, 0.f, 0.f, 0, 0, true, true};
        }
        if (udiff(y, to_coord(24)) <= static_cast<std::uint32_t>(to_coord_half(1)) &&
            (x == to_coord(39) || x == to_coord_half(39))) {
            return {11, 10, 0, 0.f, 0.f, 0, 0, true, true};
        }
    }
    if (area == 8) {
        if (!flag_set(flags, 6)) {
            if (x == to_coord_half(84) && (fix_int_u(y) - 28u) < 2u) {
                return {21, 0, 0, 0.f, 0.f, 0, 0, true, true};
            }
        } else if (!flag_set(flags, 5) && udiff(x, to_coord_half(85)) <= static_cast<std::uint32_t>(to_coord(1)) &&
                   udiff(y, to_coord(28)) <= static_cast<std::uint32_t>(to_coord_half(1))) {
            return {0, 0, 8, 52.f, 23.5f, 0x83u, 0, true, true};
        }
    }
    if (area == 19) {
        if (flag_set(flags, 27) && !flag_set(flags, 2) &&
            udiff(x, to_coord(26)) <= static_cast<std::uint32_t>(to_coord_half(2)) &&
            udiff(y, to_coord(26)) <= static_cast<std::uint32_t>(to_coord_half(3))) {
            return {3, 0, 0, 0.f, 0.f, 0, 0, true, true};
        }
        if (flag_set(flags, 2) && !flag_set(flags, 3) && x == to_coord(22) &&
            udiff(y, to_coord(12)) <= static_cast<std::uint32_t>(to_coord_half(1))) {
            return {3, 10, 0, 0.f, 0.f, 0, 0, true, true};
        }
    }
    if (area == 23 && !flag_set(flags, 10) && udiff(y, to_coord_half(12)) <= static_cast<std::uint32_t>(to_coord(1)) &&
        udiff(x, to_coord(72)) <= static_cast<std::uint32_t>(to_coord_half(1))) {
        return {0, 0, 23, 24.f, 24.f, 0x82u, 0, true, true};
    }
    if (area == 22 && flag_set(flags, 12)) {
        if (!flag_set(flags, 13)) {
            if (udiff(y, to_coord_half(31)) <= static_cast<std::uint32_t>(coord_half) &&
                udiff(x, to_coord(81)) <= static_cast<std::uint32_t>(to_coord(1))) {
                return {0, 8, 22, 5.5f, 20.f, 0x80u, 0, true, false};
            }
        } else if (!flag_set(flags, 15)) {
            if ((x == to_coord_half(2) || x == to_coord(48)) &&
                udiff(y, to_coord(7)) <= static_cast<std::uint32_t>(to_coord_half(1))) {
                return {0, 11, 22, 69.f, 11.5f, 0x81u, 0, true, true};
            }
        } else if (!flag_set(flags, 18) && !flag_set(flags, 16) && x == to_coord(61) &&
                   udiff(y, to_coord(10)) <= static_cast<std::uint32_t>(to_coord_half(1))) {
            return {0, 18, 0, 0.f, 0.f, 0, 0, true, true};
        }
    }
    if (area == 96 && (x == to_coord(1) || x == to_coord_half(1)) &&
        udiff(y, to_coord(17)) <= static_cast<std::uint32_t>(to_coord_half(1))) {
        return {0, 0, 0, 0.f, 0.f, 0, 24, false, false};
    }
    return {};
}

// Exact port of SCENA01 Scene_CheckWoodsCell (0x801fe03c) + Game_FindAreaTrigger +
// Scene_BunyanPlateBegin (0x801fe0a4). Evaluates cell-interact triggers (such
// as Bunyan's locked cabin door at AREA008 (50..51, 22) facing left).
constexpr WoodsTrigger portable_woods_cell(unsigned area, unsigned cell_x, unsigned cell_y, unsigned facing,
                                           std::uint64_t flags) {
    using detail::flag_set;
    const unsigned x = cell_x & 0xffu;
    const unsigned y = cell_y & 0xffu;
    if ((area & 0xffffu) == 8u && y == 22u && (x == 50u || x == 51u) && (facing & 0xffu) == 7u && flag_set(flags, 3) &&
        !flag_set(flags, 4)) {
        return {5, 0, 0, 0.f, 0.f, 0, 0, true, true};
    }
    return {};
}

constexpr WoodsTrigger portable_woods_step(unsigned area, float x, float y, std::uint64_t flags) {
    if (!std::isfinite(x) || !std::isfinite(y) || x < 0.f || y < 0.f || x >= 32768.f || y >= 32768.f) return {};
    return portable_woods_step_fixed(area, static_cast<std::int32_t>(x * 65536.f),
                                     static_cast<std::int32_t>(y * 65536.f), flags);
}

#ifdef COMPAT_NATIVE_WOODS
struct NativeWoodsResult {
    unsigned scene;
    unsigned sub_step;
    unsigned warp_area;
    std::int32_t warp_x;
    std::int32_t warp_y;
    unsigned warp_facing;
    unsigned set_flag;
    unsigned blocked;
    unsigned script_active;
};

extern "C" NativeWoodsResult compat_woods_step(unsigned area, std::int32_t x, std::int32_t y, std::uint64_t flags);
extern "C" NativeWoodsResult compat_woods_cell(unsigned area, unsigned cell_x, unsigned cell_y, unsigned facing,
                                               std::uint64_t flags);

inline WoodsTrigger woods_step(unsigned area, float x, float y, std::uint64_t flags) {
    if (!std::isfinite(x) || !std::isfinite(y) || x < 0.f || y < 0.f || x >= 32768.f || y >= 32768.f) return {};
    const auto r =
        compat_woods_step(area, static_cast<std::int32_t>(x * 65536.f), static_cast<std::int32_t>(y * 65536.f), flags);
    return {r.scene,
            r.sub_step,
            r.warp_area,
            static_cast<float>(r.warp_x) / 65536.f,
            static_cast<float>(r.warp_y) / 65536.f,
            r.warp_facing,
            r.set_flag,
            r.blocked != 0,
            r.script_active != 0};
}

inline WoodsTrigger woods_cell(unsigned area, unsigned cell_x, unsigned cell_y, unsigned facing, std::uint64_t flags) {
    const auto r = compat_woods_cell(area, cell_x, cell_y, facing, flags);
    return {r.scene,
            r.sub_step,
            r.warp_area,
            static_cast<float>(r.warp_x) / 65536.f,
            static_cast<float>(r.warp_y) / 65536.f,
            r.warp_facing,
            r.set_flag,
            r.blocked != 0,
            r.script_active != 0};
}
#else
inline constexpr auto woods_step = portable_woods_step;
inline constexpr auto woods_cell = portable_woods_cell;
#endif

} // namespace bof3::compat
