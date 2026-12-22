#pragma once

#include <bof3/domain/area/scene_extra_layout.hpp>

#include <array>

namespace bof3::area_scene_extra_ops {

inline void normalize_corner_cell(u8& code) noexcept {
    if ((code & 0xF0u) == 0x20u) {
        code = static_cast<u8>(code & 0x21u);
    }
}

[[nodiscard]] inline u8 sample_corner_cell(i16 cx, i16 cy, u8 mask_cells, u8 (*get_code)(i32, i32)) noexcept {
    u8 code = get_code(cx, cy);
    if (mask_cells != 0u) {
        code = static_cast<u8>(code & 0xF0u);
    }
    return code;
}

[[nodiscard]] inline u8 sample_normalized_corner(i16 cx, i16 cy, u8 mask_cells, u8 (*get_code)(i32, i32)) noexcept {
    u8 code = get_code(cx, cy);
    normalize_corner_cell(code);
    if (mask_cells != 0u) {
        code = static_cast<u8>(code & 0xF0u);
    }
    return code;
}

[[nodiscard]] inline u8 cell_neighborhood_clear(i32 pos_x, i32 pos_y, u8 wanted_code, u8 mask_cells,
                                                u8 (*get_code)(i32, i32)) noexcept {
    const i16 ix = static_cast<i16>(coord_int(pos_x));
    const i16 iy = static_cast<i16>(coord_int(pos_y));
    const bool fx = (pos_x & kHalfMask) != 0;
    const bool fy = (pos_y & kHalfMask) != 0;
    if (fx && fy) {
        const std::array<u8, 4> cells{
            sample_corner_cell(ix, iy, mask_cells, get_code),
            sample_corner_cell(static_cast<i16>(ix - 1), iy, mask_cells, get_code),
            sample_corner_cell(ix, static_cast<i16>(iy - 1), mask_cells, get_code),
            sample_corner_cell(static_cast<i16>(ix - 1), static_cast<i16>(iy - 1), mask_cells, get_code),
        };
        for (const u8 c : cells) {
            if (c == wanted_code) {
                return 0u;
            }
        }
        return 1u;
    }
    if (fx) {
        const u8 c0 = sample_corner_cell(ix, iy, mask_cells, get_code);
        const u8 c1 = sample_corner_cell(static_cast<i16>(ix - 1), iy, mask_cells, get_code);
        return (c0 == wanted_code || c1 == wanted_code) ? 0u : 1u;
    }
    if (fy) {
        const u8 c0 = sample_corner_cell(ix, iy, mask_cells, get_code);
        const u8 c1 = sample_corner_cell(ix, static_cast<i16>(iy - 1), mask_cells, get_code);
        return (c0 == wanted_code || c1 == wanted_code) ? 0u : 1u;
    }
    return sample_corner_cell(ix, iy, mask_cells, get_code) == wanted_code ? 0u : 1u;
}

[[nodiscard]] inline u8 cell_corners_lack_code(i32 pos_x, i32 pos_y, u8 wanted_code, u8 mask_cells,
                                               u8 (*get_code)(i32, i32)) noexcept {
    const i16 ix = static_cast<i16>(coord_int(pos_x));
    const i16 iy = static_cast<i16>(coord_int(pos_y));
    const bool fx = (pos_x & kHalfMask) != 0;
    const bool fy = (pos_y & kHalfMask) != 0;

    if (fx && fy) {
        const std::array<u8, 4> cells{
            sample_normalized_corner(static_cast<i16>(ix - 1), static_cast<i16>(iy + 1), mask_cells, get_code),
            sample_normalized_corner(static_cast<i16>(ix + 1), static_cast<i16>(iy - 1), mask_cells, get_code),
            sample_normalized_corner(static_cast<i16>(ix + 1), static_cast<i16>(iy + 1), mask_cells, get_code),
            sample_normalized_corner(static_cast<i16>(ix - 1), static_cast<i16>(iy - 1), mask_cells, get_code),
        };
        for (const u8 c : cells) {
            if (c == wanted_code) {
                return 0u;
            }
        }
        return 1u;
    }
    if (fx || fy) {
        const u8 c0 =
            sample_normalized_corner(static_cast<i16>(ix - 1), static_cast<i16>(iy + 1), mask_cells, get_code);
        const u8 c1 =
            sample_normalized_corner(static_cast<i16>(ix + 1), static_cast<i16>(iy - 1), mask_cells, get_code);
        return (c0 == wanted_code || c1 == wanted_code) ? 0u : 1u;
    }
    return sample_corner_cell(static_cast<i16>(ix - 1), static_cast<i16>(iy - 1), mask_cells, get_code) == wanted_code
               ? 0u
               : 1u;
}

[[nodiscard]] inline u8 area_cell_test_corners(i32 pos_x, i32 pos_y, i32 flag, i32 wanted_code, u8 mask_cells,
                                               u8 (*get_code)(i32, i32)) noexcept {
    const u8 code = static_cast<u8>(wanted_code);
    if (flag != 0) {
        return cell_corners_lack_code(pos_x, pos_y, code, mask_cells, get_code);
    }
    return cell_neighborhood_clear(pos_x, pos_y, code, mask_cells, get_code);
}

} // namespace bof3::area_scene_extra_ops
