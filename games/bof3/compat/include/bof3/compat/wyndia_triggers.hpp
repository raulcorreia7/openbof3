#pragma once

#include <bof3/compat/manor_triggers.hpp>

namespace bof3::compat {

namespace detail {

constexpr ManorTrigger wyndia_area51(i32 x, i32 y, u64 flags) noexcept {
    if (flag_set(flags, 1u)) return {};
    if (!flag_set(flags, 0u) && (fix_int_u(x) - 2u) < 3u && y == to_coord(6)) {
        return {2u, 0u, 0u, 0.f, 0.f, 0u, 0u, 0xffffu, false, false};
    }
    if (flag_set(flags, 0u) && (fix_int_u(x) - 3u) < 2u && y == to_coord(4)) {
        return {1u, 0u, 0u, 0.f, 0.f, 0u, 0u, 0xffffu, false, false};
    }
    return {};
}

constexpr ManorTrigger wyndia_area69(i32 x, i32 y, u64 flags) noexcept {
    if (flag_set(flags, 24u)) return {};
    const bool hit_east = x == to_coord_half(58) && (fix_int_u(y) - 60u) < 2u;
    const bool hit_north = y == to_coord_half(2) && (fix_int_u(x) - 31u) < 2u;
    const bool hit_south = y == to_coord_half(76) && (fix_int_u(x) - 31u) < 2u;
    if (hit_east || hit_north || hit_south) {
        return {5u, 0u, 0u, 0.f, 0.f, 0u, 0u, 18u, true, true};
    }
    return {};
}

constexpr ManorTrigger wyndia_area99(u32 cell_type, i32 x, i32 y, u64 flags) noexcept {
    if (!flag_set(flags, 27u)) {
        if (cell_type == 2u && x == to_coord_half(10) && (fix_int_u(y) - 36u) < 2u) {
            return {6u, 5u, 0u, 0.f, 0.f, 0u, 0u, 12u, true, true};
        }
        return {};
    }
    if (cell_type == 3u && y == to_coord_half(11) && (fix_int_u(x) - 5u) < 2u) {
        if (!flag_set(flags, 28u)) {
            return {6u, 15u, 0u, 0.f, 0.f, 0u, 0u, 0xffffu, true, true};
        }
        return {6u, 13u, 0u, 0.f, 0.f, 0u, 0u, 17u, true, true};
    }
    return {};
}

constexpr ManorTrigger wyndia_area37(i32 x, i32 y, u64 flags) noexcept {
    if (!flag_set(flags, 21u) && y == to_coord_half(65) && (fix_int_u(x) - 32u) < 4u) {
        return {4u, 5u, 0u, 0.f, 0.f, 0u, 0u, 51u, true, true};
    }
    return {};
}

constexpr ManorTrigger wyndia_area41(i32 x, i32 y, u64 flags) noexcept {
    if (!flag_set(flags, 7u) && (fix_int_u(y) - 7u) < 2u && x == to_coord(92)) {
        return {3u, 10u, 0u, 0.f, 0.f, 0u, 7u, 0xffffu, true, false};
    }
    return {};
}

constexpr ManorTrigger wyndia_area50(i32 x, i32 y, u64 flags) noexcept {
    if (flag_set(flags, 26u) && fix_int_u(x) == 21u && (fix_int_u(y) - 52u) < 2u) {
        return {5u, 16u, 0u, 0.f, 0.f, 0u, 0u, 31u, true, true};
    }
    return {};
}

} // namespace detail

// Exact fixed-point port of SCENA03 Scene_CheckWyndiaStep (0x801fccd8).
constexpr ManorTrigger portable_wyndia_step_fixed(u32 area, u32 cell_type, i32 x, i32 y, u64 flags) {
    using namespace detail;
    switch (area) {
    case 37u:
        return wyndia_area37(x, y, flags);
    case 41u:
        return wyndia_area41(x, y, flags);
    case 50u:
        return wyndia_area50(x, y, flags);
    case 51u:
        return wyndia_area51(x, y, flags);
    case 69u:
        return wyndia_area69(x, y, flags);
    case 99u:
        return wyndia_area99(cell_type, x, y, flags);
    default:
        return {};
    }
}

// Exact fixed-point port of SCENA03 Scene_CheckWyndiaArrive (0x801fcdc4).
constexpr ManorTrigger portable_wyndia_arrive_fixed(u32 area, i32 x, i32 y, u64 flags) {
    using namespace detail;
    if (area == 71u && !flag_set(flags, 30u) && y == to_coord(73) && (fix_int_u(x) - 14u) < 4u) {
        return {8u, 2u, 0u, 0.f, 0.f, 0u, 0u, 0xffffu, true, true};
    }
    return {};
}

// Exact port of SCENA03 Scene_CheckWyndiaCell + g_SceneWyndiaCellTriggers + Scene_PromptBoumoreBurst.
constexpr ManorTrigger portable_wyndia_cell(u32 area, u32 cell_x, u32 cell_y, u32 facing) {
    if ((area & 0xffffu) == 99u && (cell_x & 0xffu) == 35u && (cell_y & 0xffu) == 79u && (facing & 0xffu) == 1u) {
        return {7u, 0u, 0u, 0.f, 0.f, 0u, 0u, 25u, true, true};
    }
    return {};
}

constexpr ManorTrigger portable_wyndia_step(u32 area, u32 cell_type, f32 x, f32 y, u64 flags) {
    if (!std::isfinite(x) || !std::isfinite(y) || x < 0.f || y < 0.f || x >= 32768.f || y >= 32768.f) return {};
    return portable_wyndia_step_fixed(area, cell_type, static_cast<i32>(x * 65536.f), static_cast<i32>(y * 65536.f),
                                      flags);
}

constexpr ManorTrigger portable_wyndia_arrive(u32 area, f32 x, f32 y, u64 flags) {
    if (!std::isfinite(x) || !std::isfinite(y) || x < 0.f || y < 0.f || x >= 32768.f || y >= 32768.f) return {};
    return portable_wyndia_arrive_fixed(area, static_cast<i32>(x * 65536.f), static_cast<i32>(y * 65536.f), flags);
}

} // namespace bof3::compat
