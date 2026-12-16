#pragma once

#include <engine/core/types.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <utility>
#include <vector>

namespace bof3 {
using namespace engine::types;

// Typed walkmesh & terrain flags decoded at disc import.
// Upper 8 bits store the 8-way cardinal/diagonal ladder entry facing mask.
enum class CellFlags : u16 {
    None = 0u,
    Blocked = 1u << 0u,
    SplitLayer = 1u << 1u,
    SplitLayerOdd = 1u << 2u,
    Ledge = 1u << 3u,
    Ladder = 1u << 4u,
    Threshold = 1u << 5u,
    Hazard = 1u << 6u,
    Special = 1u << 7u,
};

inline constexpr u32 kCellLadderFacingShift = 8u;

[[nodiscard]] constexpr CellFlags operator|(CellFlags a, CellFlags b) noexcept {
    return static_cast<CellFlags>(std::to_underlying(a) | std::to_underlying(b));
}

[[nodiscard]] constexpr CellFlags operator&(CellFlags a, CellFlags b) noexcept {
    return static_cast<CellFlags>(std::to_underlying(a) & std::to_underlying(b));
}

constexpr CellFlags& operator|=(CellFlags& a, CellFlags b) noexcept {
    a = a | b;
    return a;
}

[[nodiscard]] constexpr bool has_flag(CellFlags flags, CellFlags bit) noexcept {
    return (std::to_underlying(flags) & std::to_underlying(bit)) != 0u;
}

[[nodiscard]] constexpr CellFlags ladder_facing_flag(u8 facing) noexcept {
    return static_cast<CellFlags>(static_cast<u16>(1u << (kCellLadderFacingShift + (facing & 7u))));
}

[[nodiscard]] constexpr bool is_cell_ordinary(CellFlags flags) noexcept {
    return flags == CellFlags::None;
}

[[nodiscard]] constexpr bool is_split_layer_passable(CellFlags from, CellFlags to) noexcept {
    if (!has_flag(to, CellFlags::SplitLayer)) return false;
    return !has_flag(from, CellFlags::SplitLayer) ||
           has_flag(from, CellFlags::SplitLayerOdd) == has_flag(to, CellFlags::SplitLayerOdd);
}

[[nodiscard]] constexpr bool is_ladder_facing_allowed(CellFlags flags, u8 facing) noexcept {
    return has_flag(flags, CellFlags::Ladder) && has_flag(flags, ladder_facing_flag(facing));
}

[[nodiscard]] constexpr bool is_ladder_climb_up_allowed(CellFlags flags, u8 facing) noexcept {
    return is_ladder_facing_allowed(flags, static_cast<u8>((facing & 7u) ^ 4u));
}

// Pure cell-code decoders for custom mod-defined areas (matches retail walkmesh semantics
// without pulling in any legacy/compat headers).
[[nodiscard]] constexpr bool cell_code_is_blocked(u8 code) noexcept {
    // The low nibble selects a variant. A raw code of 1 is open, even though a baked occupancy bit of 1 blocks.
    const u32 type = code & 0xf0u;
    return (type >= 0x10u && type <= 0x50u) || type == 0xa0u || type == 0xb0u || type == 0xf0u;
}

[[nodiscard]] constexpr bool cell_code_ladder_accepts_facing(u8 code, u8 facing) noexcept {
    if ((code & 0xf0u) != 0xb0u) return false;
    const auto dir = static_cast<u8>(code & 0x0fu);
    if (dir < 6u) return dir == facing;
    if (dir == 8u) return facing == 3u || facing == 5u;
    return false;
}

[[nodiscard]] constexpr CellFlags decode_cell_code_flags(u8 code) noexcept {
    CellFlags flags = CellFlags::None;
    if (cell_code_is_blocked(code)) flags |= CellFlags::Blocked;
    switch (code & 0xf0u) {
    case 0x20u:
        flags |= CellFlags::SplitLayer;
        if ((code & 1u) != 0u) flags |= CellFlags::SplitLayerOdd;
        break;
    case 0x70u:
        flags |= CellFlags::Ledge;
        break;
    case 0x80u:
        flags |= CellFlags::Hazard;
        break;
    case 0xb0u:
        flags |= CellFlags::Ladder;
        for (u8 facing = 0u; facing < 8u; ++facing) {
            if (cell_code_ladder_accepts_facing(code, facing)) flags |= ladder_facing_flag(facing);
        }
        break;
    case 0xc0u:
        flags |= CellFlags::Threshold;
        break;
    default:
        break;
    }
    if (code != 0u && flags == CellFlags::None) flags |= CellFlags::Special;
    return flags;
}

// Maximum walkable step-up rise in native tile units (equivalent to 2 corner units = 0.125 tiles).
inline constexpr f32 kMaxStepRiseTiles = 0.125f;

struct TerrainStepSample {
    f32 rise_tiles = 0.0f;
    bool is_step = false;

    [[nodiscard]] constexpr bool too_high() const noexcept { return is_step && rise_tiles > kMaxStepRiseTiles; }

    constexpr bool operator==(const TerrainStepSample&) const noexcept = default;
};

namespace detail {

[[nodiscard]] constexpr i32 floor_tile(f32 value) noexcept {
    const auto truncated = static_cast<i32>(value);
    return value < static_cast<f32>(truncated) ? truncated - 1 : truncated;
}

[[nodiscard]] constexpr f32 abs_f32(f32 value) noexcept {
    return value < 0.0f ? -value : value;
}

[[nodiscard]] constexpr f32 terrain_corner(Span<const std::array<f32, 4>> corner_heights, usize index,
                                           usize corner) noexcept {
    return index < corner_heights.size() ? corner_heights[index][corner] : 0.0f;
}

} // namespace detail

// Native floating-point terrain heightfield sampler on tile coordinates and half-cell edges/corners.
[[nodiscard]] constexpr f32 sample_terrain_height(u32 width, u32 height, Span<const std::array<f32, 4>> corner_heights,
                                                  Vec2 pos) noexcept {
    const i32 whole_x = detail::floor_tile(pos.x);
    const i32 whole_y = detail::floor_tile(pos.y);
    if (whole_x < 0 || whole_y < 0 || static_cast<u32>(whole_x) >= width || static_cast<u32>(whole_y) >= height) {
        return 0.0f;
    }
    const auto col = static_cast<usize>(whole_x);
    const auto row = static_cast<usize>(whole_y);
    const auto w = static_cast<usize>(width);
    const usize idx = row * w + col;
    const bool hx = (pos.x - static_cast<f32>(whole_x)) >= 0.5f;
    const bool hy = (pos.y - static_cast<f32>(whole_y)) >= 0.5f;
    if (!hx && !hy) {
        const f32 c1 = detail::terrain_corner(corner_heights, idx, 1);
        const f32 c2 = detail::terrain_corner(corner_heights, idx, 2);
        return (c1 + c2) * 0.5f;
    }
    if (hx != hy) {
        std::array<f32, 4> c{};
        if (hx) {
            if (col + 1 >= w) return 0.0f;
            c[0] = detail::terrain_corner(corner_heights, idx, 1);
            c[1] = detail::terrain_corner(corner_heights, idx, 3);
            c[2] = detail::terrain_corner(corner_heights, idx + 1, 0);
            c[3] = detail::terrain_corner(corner_heights, idx + 1, 2);
        } else {
            if (row + 1 >= height) return 0.0f;
            c[0] = detail::terrain_corner(corner_heights, idx, 2);
            c[1] = detail::terrain_corner(corner_heights, idx, 3);
            c[2] = detail::terrain_corner(corner_heights, idx + w, 0);
            c[3] = detail::terrain_corner(corner_heights, idx + w, 1);
        }
        return std::max(c[0] + c[1], c[2] + c[3]) * 0.5f;
    }
    if (col + 1 >= w || row + 1 >= height) return 0.0f;
    const f32 c0 = detail::terrain_corner(corner_heights, idx, 3);
    const f32 c1 = detail::terrain_corner(corner_heights, idx + 1, 2);
    const f32 c2 = detail::terrain_corner(corner_heights, idx + w + 1, 0);
    const f32 c3 = detail::terrain_corner(corner_heights, idx + w, 1);
    return std::max({c0, c1, c2, c3});
}

// Native floating-point step-rise sampler for a movement direction mode (0..7).
[[nodiscard]] constexpr TerrainStepSample sample_terrain_step(u32 width, u32 height,
                                                              Span<const std::array<f32, 4>> corner_heights, Vec2 pos,
                                                              u8 facing_mode) noexcept {
    const i32 whole_x = detail::floor_tile(pos.x);
    const i32 whole_y = detail::floor_tile(pos.y);
    if (whole_x < 0 || whole_y < 0 || static_cast<u32>(whole_x) >= width || static_cast<u32>(whole_y) >= height) {
        return {0.0f, false};
    }
    const auto col = static_cast<usize>(whole_x);
    const auto row = static_cast<usize>(whole_y);
    const auto w = static_cast<usize>(width);
    const usize idx = row * w + col;
    const bool hx = (pos.x - static_cast<f32>(whole_x)) >= 0.5f;
    const bool hy = (pos.y - static_cast<f32>(whole_y)) >= 0.5f;
    if (!hx && !hy) {
        const f32 c1 = detail::terrain_corner(corner_heights, idx, 1);
        const f32 c2 = detail::terrain_corner(corner_heights, idx, 2);
        return {(c1 + c2) * 0.5f, false};
    }
    if (hx != hy) {
        std::array<f32, 4> c{};
        if (hx) {
            if (col + 1 >= w) return {0.0f, false};
            c[0] = detail::terrain_corner(corner_heights, idx, 1);
            c[1] = detail::terrain_corner(corner_heights, idx, 3);
            c[2] = detail::terrain_corner(corner_heights, idx + 1, 0);
            c[3] = detail::terrain_corner(corner_heights, idx + 1, 2);
        } else {
            if (row + 1 >= height) return {0.0f, false};
            c[0] = detail::terrain_corner(corner_heights, idx, 2);
            c[1] = detail::terrain_corner(corner_heights, idx, 3);
            c[2] = detail::terrain_corner(corner_heights, idx + w, 0);
            c[3] = detail::terrain_corner(corner_heights, idx + w, 1);
        }
        if (c[0] == c[2] && c[1] == c[3]) {
            return {(c[0] + c[1]) * 0.5f, false};
        }
        return {detail::abs_f32((c[0] + c[1]) - (c[2] + c[3])) * 0.5f, true};
    }
    if (col + 1 >= w || row + 1 >= height) return {0.0f, false};
    const std::array<f32, 4> c{
        detail::terrain_corner(corner_heights, idx, 3),
        detail::terrain_corner(corner_heights, idx + 1, 2),
        detail::terrain_corner(corner_heights, idx + w + 1, 0),
        detail::terrain_corner(corner_heights, idx + w, 1),
    };
    if (c[0] == c[1] && c[0] == c[2] && c[0] == c[3]) {
        return {c[0], false};
    }
    if ((facing_mode & 1u) != 0u) {
        const usize side = (facing_mode >> 1u) & 3u;
        const f32 top = std::max(c[side], c[(side + 1u) & 3u]);
        return {detail::abs_f32(top - c[(side + 2u) & 3u]), true};
    }
    const usize dir = (facing_mode >> 1u) & 3u;
    return {detail::abs_f32(c[dir] - c[(dir + 2u) & 3u]), true};
}

// Coordinates in field units, y up. Corners follow atlas order TL, TR, BL, BR.
struct MapQuad {
    std::array<Vec3, 4> vertices{};
    u32 texture = 0;
    u16 gate = 0x4001u;
    bool semi_transparent = false;
    u8 abr = 0u;
};

struct CellPatch {
    u8 x = 0;
    u8 y = 0;
    u16 gate = 0x4001u;
    u16 grid = 0u;
    u8 code = 0u;
    CellFlags flags = CellFlags::None;
    std::array<f32, 4> corners{};
    bool has_corners = false;
};

enum class TileAnimGate : u8 {
    Always = 0,
    Disabled,
    LocalFlag,
};

struct TileAnimation {
    u32 slot = 0, period = 0;
    std::vector<std::pair<u32, u32>> frames; // Last inclusive 30 Hz step and atlas slot.
    TileAnimGate gate_kind = TileAnimGate::Always;
    u32 gate_bank = 0;
    u16 gate_flag = 0;
    bool gate_negated = false;
    f32 frame_rate_hz = 30.0f;
};

// Textured 3D quad from an area overlay's AreaDefRow / PanelPiece table, in local tile units.
struct AreaModelQuad {
    std::array<Vec3, 4> vertices{};
    Vec3 normal{0.0f, 1.0f, 0.0f};
    std::array<Vec2, 4> uv{};
    u32 texture = 0u;
};

struct AreaModel {
    std::vector<AreaModelQuad> quads;
    bool semi_transparent = false;
    u8 abr = 0u;
    bool lit = false;
    u8 sort_bias = 0u;
};

} // namespace bof3
