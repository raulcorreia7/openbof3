#pragma once

#include <bof3/types.hpp>

#include <cstddef>

namespace bof3::sys {

// PSX GTE fixed-point 1.0 (12 fractional bits).
inline constexpr i16 kFixedOne = 4096;

// Panel sort row matching PSX decomp layout (12 bytes on 32-bit, 24 bytes on LP64).
struct PanelSortItem {
    u8* primitive = nullptr;
    u16 z = 0;
    u16 tagged_z = 0;
    u8* work = nullptr;
};

static_assert(sizeof(PanelSortItem) == (sizeof(void*) == 4 ? 12 : 24));

// PSX GTE MATRIX layout (3x3 short rotation/scale plus 3x int32 translation).
struct Matrix {
    i16 m[3][3];
    i32 t[3];
};

static_assert(sizeof(Matrix) == 32);
static_assert(offsetof(Matrix, t) == 20);

// PSX DVECTOR / Pos2 layout.
struct Pos2 {
    i16 vx;
    i16 vy;
};

static_assert(sizeof(Pos2) == 4);

// Swaps two PanelSortItem entries (12 bytes on 32-bit PSX, 24 bytes on LP64).
constexpr void swap_panel_sort_items(PanelSortItem& a, PanelSortItem& b) noexcept {
    const PanelSortItem held = b;
    b = a;
    a = held;
}

// Sets the 3x3 diagonal of matrix to kFixedOne (4096) and off-diagonals to 0 without touching t[3].
constexpr void set_identity(Matrix& matrix) noexcept {
    matrix.m[0][0] = kFixedOne;
    matrix.m[0][1] = 0;
    matrix.m[0][2] = 0;
    matrix.m[1][0] = 0;
    matrix.m[1][1] = kFixedOne;
    matrix.m[1][2] = 0;
    matrix.m[2][0] = 0;
    matrix.m[2][1] = 0;
    matrix.m[2][2] = kFixedOne;
}

// Cross product of (first_point - origin) and (second_point - first_point),
// truncated to signed 16-bit before sign-extending to 32-bit to match retail cwtl.
[[nodiscard]] constexpr i32 triangle_winding(const Pos2& origin, const Pos2& first_point,
                                             const Pos2& second_point) noexcept {
    const u32 dx1 = static_cast<u32>(static_cast<i32>(first_point.vx) - static_cast<i32>(origin.vx));
    const u32 dy2 = static_cast<u32>(static_cast<i32>(second_point.vy) - static_cast<i32>(first_point.vy));
    const u32 dy1 = static_cast<u32>(static_cast<i32>(first_point.vy) - static_cast<i32>(origin.vy));
    const u32 dx2 = static_cast<u32>(static_cast<i32>(second_point.vx) - static_cast<i32>(first_point.vx));
    const u16 wrapped = static_cast<u16>((dx1 * dy2) - (dy1 * dx2));
    return static_cast<i32>(static_cast<i16>(wrapped));
}

} // namespace bof3::sys
