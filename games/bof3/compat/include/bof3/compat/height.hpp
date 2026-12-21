#pragma once

#include <bof3/types.hpp>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <utility>

namespace bof3::compat {

struct HeightStepSample {
    i16 height = 0;
    bool is_step = false;

    [[nodiscard]] constexpr bool too_high() const noexcept {
        // Area_IsStepTooHighAt (0x801a21ec) & Party_IsStepTooHighRead (0x801bb760):
        // blocks when scratchpad step flag is nonzero and (step_height << 16) > 0x400000.
        return is_step && height > 0x40;
    }

    constexpr bool operator==(const HeightStepSample&) const noexcept = default;
};

namespace detail {

[[nodiscard]] constexpr i8 cell_corner(std::span<const std::array<i8, 4>> corners, std::span<const i8> heights,
                                       usize index, usize corner, bool offset_enabled) noexcept {
    const i32 base = index < corners.size() ? corners[index][corner] : 0;
    const i32 lift = (offset_enabled && index < heights.size()) ? heights[index] : 0;
    return static_cast<i8>(base + lift);
}

[[nodiscard]] constexpr i32 abs_i32(i32 v) noexcept {
    return v < 0 ? -v : v;
}

} // namespace detail

// Area_HeightSample (0x8015477C): samples the 4-corner terrain heightfield at a
// 16.16 fixed-point map coordinate on the half-cell lattice.
[[nodiscard]] constexpr i16 sample_area_height(u32 width, u32 height, std::span<const std::array<i8, 4>> corners,
                                               std::span<const i8> heights, i32 x, i32 y,
                                               bool offset_enabled = false) noexcept {
    const i32 whole_x = x >> 16;
    const i32 whole_y = y >> 16;
    if (whole_x < 0 || whole_y < 0 || std::cmp_greater_equal(whole_x, width) ||
        std::cmp_greater_equal(whole_y, height)) {
        return 0;
    }
    const auto col = static_cast<usize>(whole_x);
    const auto row = static_cast<usize>(whole_y);
    const auto w = static_cast<usize>(width);
    const usize idx = row * w + col;
    const bool hx = (static_cast<u32>(x) & 0x8000u) != 0u;
    const bool hy = (static_cast<u32>(y) & 0x8000u) != 0u;
    if (!hx && !hy) {
        const auto c1 = detail::cell_corner(corners, heights, idx, 1, offset_enabled);
        const auto c2 = detail::cell_corner(corners, heights, idx, 2, offset_enabled);
        return static_cast<i16>((c1 + c2) * 16);
    }
    if (hx != hy) {
        i8 c[4]{};
        if (hx) {
            if (col + 1 >= w) return 0;
            c[0] = detail::cell_corner(corners, heights, idx, 1, offset_enabled);
            c[1] = detail::cell_corner(corners, heights, idx, 3, offset_enabled);
            c[2] = detail::cell_corner(corners, heights, idx + 1, 0, offset_enabled);
            c[3] = detail::cell_corner(corners, heights, idx + 1, 2, offset_enabled);
        } else {
            if (row + 1 >= height) return 0;
            c[0] = detail::cell_corner(corners, heights, idx, 2, offset_enabled);
            c[1] = detail::cell_corner(corners, heights, idx, 3, offset_enabled);
            c[2] = detail::cell_corner(corners, heights, idx + w, 0, offset_enabled);
            c[3] = detail::cell_corner(corners, heights, idx + w, 1, offset_enabled);
        }
        const i32 upper = c[0] + c[1];
        const i32 lower = c[2] + c[3];
        return static_cast<i16>((lower < upper ? upper : lower) * 16);
    }
    if (col + 1 >= w || row + 1 >= height) return 0;
    const i8 c0 = detail::cell_corner(corners, heights, idx, 3, offset_enabled);
    const i8 c1 = detail::cell_corner(corners, heights, idx + 1, 2, offset_enabled);
    const i8 c2 = detail::cell_corner(corners, heights, idx + w + 1, 0, offset_enabled);
    const i8 c3 = detail::cell_corner(corners, heights, idx + w, 1, offset_enabled);
    const auto best = std::max({c0, c1, c2, c3});
    return static_cast<i16>(static_cast<i32>(best) << 5);
}

// Area_HeightGet (0x80154ABC): returns the height or corner-edge rise for a
// given facing mode (0..7) and whether an abrupt height step exists at (x, y).
[[nodiscard]] constexpr HeightStepSample sample_area_step_height(u32 width, u32 height,
                                                                 std::span<const std::array<i8, 4>> corners,
                                                                 std::span<const i8> heights, i32 x, i32 y, u8 mode,
                                                                 bool offset_enabled = false) noexcept {
    const i32 whole_x = x >> 16;
    const i32 whole_y = y >> 16;
    if (whole_x < 0 || whole_y < 0 || std::cmp_greater_equal(whole_x, width) ||
        std::cmp_greater_equal(whole_y, height)) {
        return {0, false};
    }
    const auto col = static_cast<usize>(whole_x);
    const auto row = static_cast<usize>(whole_y);
    const auto w = static_cast<usize>(width);
    const usize idx = row * w + col;
    const bool hx = (static_cast<u32>(x) & 0x8000u) != 0u;
    const bool hy = (static_cast<u32>(y) & 0x8000u) != 0u;
    if (!hx && !hy) {
        const auto c1 = detail::cell_corner(corners, heights, idx, 1, offset_enabled);
        const auto c2 = detail::cell_corner(corners, heights, idx, 2, offset_enabled);
        return {static_cast<i16>((c1 + c2) * 16), false};
    }
    if (hx != hy) {
        i8 c[4]{};
        if (hx) {
            if (col + 1 >= w) return {0, false};
            c[0] = detail::cell_corner(corners, heights, idx, 1, offset_enabled);
            c[1] = detail::cell_corner(corners, heights, idx, 3, offset_enabled);
            c[2] = detail::cell_corner(corners, heights, idx + 1, 0, offset_enabled);
            c[3] = detail::cell_corner(corners, heights, idx + 1, 2, offset_enabled);
        } else {
            if (row + 1 >= height) return {0, false};
            c[0] = detail::cell_corner(corners, heights, idx, 2, offset_enabled);
            c[1] = detail::cell_corner(corners, heights, idx, 3, offset_enabled);
            c[2] = detail::cell_corner(corners, heights, idx + w, 0, offset_enabled);
            c[3] = detail::cell_corner(corners, heights, idx + w, 1, offset_enabled);
        }
        if (c[0] == c[2] && c[1] == c[3]) {
            return {static_cast<i16>((c[0] + c[1]) * 16), false};
        }
        const i32 upper = c[0] + c[1];
        const i32 lower = c[2] + c[3];
        return {static_cast<i16>(detail::abs_i32(upper - lower) * 16), true};
    }
    if (col + 1 >= w || row + 1 >= height) return {0, false};
    const std::array<i8, 4> c{
        detail::cell_corner(corners, heights, idx, 3, offset_enabled),
        detail::cell_corner(corners, heights, idx + 1, 2, offset_enabled),
        detail::cell_corner(corners, heights, idx + w + 1, 0, offset_enabled),
        detail::cell_corner(corners, heights, idx + w, 1, offset_enabled),
    };
    if (c[0] == c[1] && c[0] == c[2] && c[0] == c[3]) {
        return {static_cast<i16>(static_cast<i32>(c[0]) << 5), false};
    }
    if ((mode & 1u) != 0u) {
        const usize side = (mode >> 1u) & 3u;
        const i8 top = c[side] < c[(side + 1u) & 3u] ? c[(side + 1u) & 3u] : c[side];
        const i32 drop = static_cast<i32>(top) - static_cast<i32>(c[(side + 2u) & 3u]);
        return {static_cast<i16>(detail::abs_i32(drop) * 32), true};
    }
    const usize facing = (mode >> 1u) & 3u;
    const i32 drop = static_cast<i32>(c[facing]) - static_cast<i32>(c[(facing + 2u) & 3u]);
    return {static_cast<i16>(detail::abs_i32(drop) * 32), true};
}

} // namespace bof3::compat
