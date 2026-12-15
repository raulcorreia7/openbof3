#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

namespace bof3::compat {

struct HeightStepSample {
    std::int16_t height = 0;
    bool is_step = false;

    [[nodiscard]] constexpr bool too_high() const noexcept {
        // Area_IsStepTooHighAt (0x801a21ec) & Party_IsStepTooHighRead (0x801bb760):
        // blocks when scratchpad step flag is nonzero and (step_height << 16) > 0x400000.
        return is_step && height > 0x40;
    }

    constexpr bool operator==(const HeightStepSample&) const noexcept = default;
};

namespace detail {

[[nodiscard]] constexpr std::int8_t cell_corner(std::span<const std::array<std::int8_t, 4>> corners,
                                                std::span<const std::int8_t> heights, std::size_t index,
                                                std::size_t corner, bool offset_enabled) noexcept {
    const std::int32_t base = index < corners.size() ? corners[index][corner] : 0;
    const std::int32_t lift = (offset_enabled && index < heights.size()) ? heights[index] : 0;
    return static_cast<std::int8_t>(base + lift);
}

[[nodiscard]] constexpr std::int32_t abs_i32(std::int32_t v) noexcept {
    return v < 0 ? -v : v;
}

} // namespace detail

// Area_HeightSample (0x8015477C): samples the 4-corner terrain heightfield at a
// 16.16 fixed-point map coordinate on the half-cell lattice.
[[nodiscard]] constexpr std::int16_t sample_area_height(std::uint32_t width, std::uint32_t height,
                                                        std::span<const std::array<std::int8_t, 4>> corners,
                                                        std::span<const std::int8_t> heights, std::int32_t x,
                                                        std::int32_t y, bool offset_enabled = false) noexcept {
    const std::int32_t whole_x = x >> 16;
    const std::int32_t whole_y = y >> 16;
    if (whole_x < 0 || whole_y < 0 || static_cast<std::uint32_t>(whole_x) >= width ||
        static_cast<std::uint32_t>(whole_y) >= height) {
        return 0;
    }
    const auto col = static_cast<std::size_t>(whole_x);
    const auto row = static_cast<std::size_t>(whole_y);
    const auto w = static_cast<std::size_t>(width);
    const std::size_t idx = row * w + col;
    const bool hx = (static_cast<std::uint32_t>(x) & 0x8000u) != 0u;
    const bool hy = (static_cast<std::uint32_t>(y) & 0x8000u) != 0u;
    if (!hx && !hy) {
        const std::int32_t c1 = detail::cell_corner(corners, heights, idx, 1, offset_enabled);
        const std::int32_t c2 = detail::cell_corner(corners, heights, idx, 2, offset_enabled);
        return static_cast<std::int16_t>((c1 + c2) * 16);
    }
    if (hx != hy) {
        std::int8_t c[4]{};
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
        const std::int32_t upper = c[0] + c[1];
        const std::int32_t lower = c[2] + c[3];
        return static_cast<std::int16_t>((lower < upper ? upper : lower) * 16);
    }
    if (col + 1 >= w || row + 1 >= height) return 0;
    const std::int8_t c0 = detail::cell_corner(corners, heights, idx, 3, offset_enabled);
    const std::int8_t c1 = detail::cell_corner(corners, heights, idx + 1, 2, offset_enabled);
    const std::int8_t c2 = detail::cell_corner(corners, heights, idx + w + 1, 0, offset_enabled);
    const std::int8_t c3 = detail::cell_corner(corners, heights, idx + w, 1, offset_enabled);
    std::int8_t best = c0;
    if (c1 > best) best = c1;
    if (c2 > best) best = c2;
    if (c3 > best) best = c3;
    return static_cast<std::int16_t>(static_cast<std::int32_t>(best) << 5);
}

// Area_HeightGet (0x80154ABC): returns the height or corner-edge rise for a
// given facing mode (0..7) and whether an abrupt height step exists at (x, y).
[[nodiscard]] constexpr HeightStepSample sample_area_step_height(std::uint32_t width, std::uint32_t height,
                                                                 std::span<const std::array<std::int8_t, 4>> corners,
                                                                 std::span<const std::int8_t> heights, std::int32_t x,
                                                                 std::int32_t y, std::uint8_t mode,
                                                                 bool offset_enabled = false) noexcept {
    const std::int32_t whole_x = x >> 16;
    const std::int32_t whole_y = y >> 16;
    if (whole_x < 0 || whole_y < 0 || static_cast<std::uint32_t>(whole_x) >= width ||
        static_cast<std::uint32_t>(whole_y) >= height) {
        return {0, false};
    }
    const auto col = static_cast<std::size_t>(whole_x);
    const auto row = static_cast<std::size_t>(whole_y);
    const auto w = static_cast<std::size_t>(width);
    const std::size_t idx = row * w + col;
    const bool hx = (static_cast<std::uint32_t>(x) & 0x8000u) != 0u;
    const bool hy = (static_cast<std::uint32_t>(y) & 0x8000u) != 0u;
    if (!hx && !hy) {
        const std::int32_t c1 = detail::cell_corner(corners, heights, idx, 1, offset_enabled);
        const std::int32_t c2 = detail::cell_corner(corners, heights, idx, 2, offset_enabled);
        return {static_cast<std::int16_t>((c1 + c2) * 16), false};
    }
    if (hx != hy) {
        std::int8_t c[4]{};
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
            return {static_cast<std::int16_t>((c[0] + c[1]) * 16), false};
        }
        const std::int32_t upper = c[0] + c[1];
        const std::int32_t lower = c[2] + c[3];
        return {static_cast<std::int16_t>(detail::abs_i32(upper - lower) * 16), true};
    }
    if (col + 1 >= w || row + 1 >= height) return {0, false};
    const std::array<std::int8_t, 4> c{
        detail::cell_corner(corners, heights, idx, 3, offset_enabled),
        detail::cell_corner(corners, heights, idx + 1, 2, offset_enabled),
        detail::cell_corner(corners, heights, idx + w + 1, 0, offset_enabled),
        detail::cell_corner(corners, heights, idx + w, 1, offset_enabled),
    };
    if (c[0] == c[1] && c[0] == c[2] && c[0] == c[3]) {
        return {static_cast<std::int16_t>(static_cast<std::int32_t>(c[0]) << 5), false};
    }
    if ((mode & 1u) != 0u) {
        const std::size_t side = (mode >> 1u) & 3u;
        const std::int8_t top = c[side] < c[(side + 1u) & 3u] ? c[(side + 1u) & 3u] : c[side];
        const std::int32_t drop = static_cast<std::int32_t>(top) - static_cast<std::int32_t>(c[(side + 2u) & 3u]);
        return {static_cast<std::int16_t>(detail::abs_i32(drop) * 32), true};
    }
    const std::size_t facing = (mode >> 1u) & 3u;
    const std::int32_t drop = static_cast<std::int32_t>(c[facing]) - static_cast<std::int32_t>(c[(facing + 2u) & 3u]);
    return {static_cast<std::int16_t>(detail::abs_i32(drop) * 32), true};
}

} // namespace bof3::compat
