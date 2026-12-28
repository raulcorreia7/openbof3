#pragma once

#include <bof3/assets/schema/terrain.hpp>
#include <bof3/assets/schema/types.hpp>
#include <bof3/assets/schema/walk_cells.hpp>
#include <engine/core/math/vector.hpp>
#include <engine/core/types.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <utility>
#include <vector>

namespace bof3 {
using ::core::f32;
using ::core::f64;
using ::core::Span;
using ::core::u16;
using ::core::u32;
using ::core::u8;
using ::core::usize;
using ::core::Vec2;
using ::core::Vec3;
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
    LadderFacingMask = 0xff00u,
};

inline constexpr u32 kCellLadderFacingShift = 8u;
inline constexpr u8 kFacingIndexMask = 7u;
inline constexpr u8 kFacingOppositeXor = 4u;
inline constexpr u8 kFacingCount = 8u;
inline constexpr u32 kCellCodeTypeMask = 0xf0u;
inline constexpr u8 kCellCodeVariantMask = 0x0fu;
inline constexpr u32 kCellCodeBlockedMin = 0x10u;
inline constexpr u32 kCellCodeBlockedMax = 0x50u;
inline constexpr u32 kCellCodeSplitLayer = 0x20u;
inline constexpr u32 kCellCodeLedge = 0x70u;
inline constexpr u32 kCellCodeHazard = 0x80u;
inline constexpr u32 kCellCodeAltBlocked = 0xa0u;
inline constexpr u32 kCellCodeLadder = 0xb0u;
inline constexpr u32 kCellCodeThreshold = 0xc0u;
inline constexpr u32 kCellCodeWall = 0xf0u;
inline constexpr usize kQuadCornerCount = 4u;
inline constexpr u16 kDefaultMapGate = 0x4001u;
inline constexpr f32 kDefaultTileAnimFrameRateHz = 30.0f;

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

[[nodiscard]] constexpr bool HasFlag(CellFlags flags, CellFlags bit) noexcept {
    return (std::to_underlying(flags) & std::to_underlying(bit)) != 0u;
}

[[nodiscard]] constexpr CellFlags LadderFacingFlag(u8 facing) noexcept {
    return static_cast<CellFlags>(static_cast<u16>(1u << (kCellLadderFacingShift + (facing & kFacingIndexMask))));
}

[[nodiscard]] constexpr bool IsCellOrdinary(CellFlags flags) noexcept {
    return flags == CellFlags::None;
}

[[nodiscard]] constexpr bool IsSplitLayerPassable(CellFlags from, CellFlags to) noexcept {
    if (!HasFlag(to, CellFlags::SplitLayer)) return false;
    return !HasFlag(from, CellFlags::SplitLayer) ||
           HasFlag(from, CellFlags::SplitLayerOdd) == HasFlag(to, CellFlags::SplitLayerOdd);
}

[[nodiscard]] constexpr bool IsLadderFacingAllowed(CellFlags flags, u8 facing) noexcept {
    return HasFlag(flags, CellFlags::Ladder) && HasFlag(flags, LadderFacingFlag(facing));
}

[[nodiscard]] constexpr bool IsLadderClimbUpAllowed(CellFlags flags, u8 facing) noexcept {
    return IsLadderFacingAllowed(flags, static_cast<u8>((facing & kFacingIndexMask) ^ kFacingOppositeXor));
}

// Pure cell-code decoders for custom mod-defined areas (matches retail walkmesh semantics
// with zero importer dependencies).
[[nodiscard]] constexpr bool CellCodeIsBlocked(u8 code) noexcept {
    // The low nibble selects a variant. A raw code of 1 is open, even though a baked occupancy bit of 1 blocks.
    const u32 type = code & kCellCodeTypeMask;
    return (type >= kCellCodeBlockedMin && type <= kCellCodeBlockedMax) || type == kCellCodeAltBlocked ||
           type == kCellCodeLadder || type == kCellCodeWall;
}

[[nodiscard]] constexpr bool CellCodeLadderAcceptsFacing(u8 code, u8 facing) noexcept {
    if ((code & kCellCodeTypeMask) != kCellCodeLadder) return false;
    return WalkCells::AcceptsLadder(code & kCellCodeVariantMask, static_cast<WalkFacing>(facing));
}

[[nodiscard]] constexpr CellFlags DecodeCellCodeFlags(u8 code) noexcept {
    CellFlags flags = CellFlags::None;
    if (CellCodeIsBlocked(code)) flags |= CellFlags::Blocked;
    switch (code & kCellCodeTypeMask) {
    case kCellCodeSplitLayer:
        flags |= CellFlags::SplitLayer;
        if ((code & 1u) != 0u) flags |= CellFlags::SplitLayerOdd;
        break;
    case kCellCodeLedge:
        flags |= CellFlags::Ledge;
        break;
    case kCellCodeHazard:
        flags |= CellFlags::Hazard;
        break;
    case kCellCodeLadder:
        flags |= CellFlags::Ladder;
        for (u8 facing = 0u; facing < kFacingCount; ++facing) {
            if (CellCodeLadderAcceptsFacing(code, facing)) flags |= LadderFacingFlag(facing);
        }
        break;
    case kCellCodeThreshold:
        flags |= CellFlags::Threshold;
        break;
    default:
        break;
    }
    if (code != 0u && flags == CellFlags::None) flags |= CellFlags::Special;
    return flags;
}

namespace internal {

[[nodiscard]] constexpr TerrainContact
MapContact(u32 width, u32 height, Span<const std::array<f32, kQuadCornerCount>> corners, Vec2 pos) noexcept {
    const bool inside = pos.x >= 0 && pos.y >= 0 && static_cast<f64>(pos.x) < width && static_cast<f64>(pos.y) < height;
    if (!inside) return {};
    const auto x = static_cast<usize>(pos.x);
    const auto y = static_cast<usize>(pos.y);
    const bool hx = pos.x - static_cast<f32>(x) >= 0.5f;
    const bool hy = pos.y - static_cast<f32>(y) >= 0.5f;
    if ((hx && x + 1 >= width) || (hy && y + 1 >= height)) return {};
    return SampleTerrainContact(y * width + x, width, hx, hy, [corners](usize index, usize corner) {
        return index < corners.size() ? corners[index][corner] : 0.0f;
    });
}

} // namespace internal

[[nodiscard]] constexpr f32 SampleTerrainHeight(u32 width, u32 height,
                                                Span<const std::array<f32, kQuadCornerCount>> corner_heights,
                                                Vec2 pos) noexcept {
    return internal::MapContact(width, height, corner_heights, pos).Height();
}

[[nodiscard]] constexpr TerrainStepSample
SampleTerrainStep(u32 width, u32 height, Span<const std::array<f32, kQuadCornerCount>> corner_heights, Vec2 pos,
                  u8 facing_mode) noexcept {
    return internal::MapContact(width, height, corner_heights, pos).Step(facing_mode);
}

// Coordinates in field units, y up. Corners follow atlas order TL, TR, BL, BR.
struct MapQuad {
    std::array<Vec3, kQuadCornerCount> vertices{};
    u32 texture = 0;
    u16 gate = kDefaultMapGate;
    bool semi_transparent = false;
    u8 abr = 0u;
};

struct CellPatch {
    u8 x = 0;
    u8 y = 0;
    u16 gate = kDefaultMapGate;
    u16 grid = 0u;
    u8 code = 0u;
    CellFlags flags = CellFlags::None;
    std::array<f32, kQuadCornerCount> corners{};
    bool has_corners = false;
    bool has_false_branch = false;
    u16 false_grid = 0u;
    u8 false_code = 0u;
    CellFlags false_flags = CellFlags::None;
    std::array<f32, kQuadCornerCount> false_corners{};
    bool false_has_corners = false;
};

enum class TileAnimGate : u8 {
    Always = 0,
    Disabled,
    LocalFlag,
    SceneScript,
    SceneMode,
    CellType,
    LookOrShop,
    CameraYaw,
    SceneRecord,
};

struct TileAnimation {
    u32 slot = 0, period = 0;
    std::vector<std::pair<u32, u32>> frames; // Last inclusive 30 Hz step and atlas slot.
    TileAnimGate gate_kind = TileAnimGate::Always;
    u32 gate_bank = 0;
    u16 gate_flag = 0;
    bool gate_negated = false;
    f32 frame_rate_hz = kDefaultTileAnimFrameRateHz;
};

// Textured 3D quad from an area overlay's AreaDefRow / PanelPiece table, in local tile units.
struct AreaModelQuad {
    std::array<Vec3, kQuadCornerCount> vertices{};
    Vec3 normal{0.0f, 1.0f, 0.0f};
    std::array<Vec2, kQuadCornerCount> uv{};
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
