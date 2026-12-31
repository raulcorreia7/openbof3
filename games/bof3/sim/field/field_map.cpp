#include <bof3/sim/field/field_map.hpp>
#include <bof3/systems/field/rock_collision.hpp>
#include <engine/core/bytes.hpp>

#include <algorithm>
#include <cmath>
#include <cstdlib>

namespace bof3::sim_field {
namespace {

constexpr usize kBundleHeaderBytes = 48u;
constexpr usize kWordBytes = 4u;

[[nodiscard]] constexpr i32 FixInt(i32 fixed) noexcept {
    return fixed >> kCoordShift;
}

[[nodiscard]] constexpr u32 FixFrac(i32 fixed) noexcept {
    return static_cast<u32>(fixed) & kCoordFracMask;
}

[[nodiscard]] constexpr i8 LiftedCorner(const FieldTile& tile, usize corner_idx, bool offset_enabled) noexcept {
    const i32 lift = offset_enabled ? static_cast<i32>(tile.height_offset) : 0;
    return static_cast<i8>(static_cast<i32>(tile.corners[corner_idx]) + lift);
}

[[nodiscard]] constexpr bool IsHalfCellOob(i32 snapped_x, i32 snapped_y, i32 whole_x, i32 whole_y, i32 width,
                                           i32 height) noexcept {
    if ((static_cast<u32>(snapped_x) & kCoordFracMask) != 0u && whole_x + 1 >= width) return true;
    if ((static_cast<u32>(snapped_y) & kCoordFracMask) != 0u && whole_y + 1 >= height) return true;
    return false;
}

struct RockMapBridge {
    const FieldMapGrid* map = nullptr;

    static i32 Grid(void* ctx, i32 cell_x, i32 cell_y) noexcept {
        return static_cast<const RockMapBridge*>(ctx)->map->GetGridValue(cell_x, cell_y);
    }
    static i32 Height(void* ctx, i32 x, i32 y) noexcept {
        return static_cast<const RockMapBridge*>(ctx)->map->SampleHeight(x, y, false);
    }
    static i32 Code(void* ctx, i32 cell_x, i32 cell_y) noexcept {
        return static_cast<const RockMapBridge*>(ctx)->map->GetCellCode(cell_x, cell_y);
    }
    static i32 Probe(void* ctx, i32 x, i32 y, u32 direction) noexcept {
        bool is_step = false;
        const i16 h = static_cast<const RockMapBridge*>(ctx)->map->SampleHeightStep(
            x, y, static_cast<u8>(direction & 7u), false, is_step);
        return (is_step && h > kMaxWalkStepRise) ? 1 : 0;
    }
};

} // namespace

FieldMapGrid::FieldMapGrid(u8 width, u8 height, i8 flat_corner_height, u8 default_code) {
    Resize(width, height, flat_corner_height, default_code);
}

Expected<FieldMapGrid, Str> FieldMapGrid::ParseMapBundleBytes(Span<const byte> bytes) {
    if (bytes.size() < kBundleHeaderBytes) {
        return std::unexpected(Str{"area map bundle smaller than 48-byte header"});
    }
    const u8 width = std::to_integer<u8>(bytes[0u]);
    const u8 height = std::to_integer<u8>(bytes[1u]);
    const usize count = static_cast<usize>(width) * static_cast<usize>(height);
    if (count == 0u) {
        return std::unexpected(Str{"area map bundle has zero grid dimensions"});
    }
    const usize grid_off = static_cast<usize>(::core::LoadLe<u16>(bytes.data() + 2u)) * kWordBytes;
    const usize code_off = static_cast<usize>(::core::LoadLe<u16>(bytes.data() + 20u)) * kWordBytes;
    const u16 scroll_seat = ::core::LoadLe<u16>(bytes.data() + 30u);
    const usize height_off = static_cast<usize>(::core::LoadLe<u16>(bytes.data() + 42u)) * kWordBytes;

    const usize corners_end = kBundleHeaderBytes + count * 4u;
    if (corners_end > bytes.size() || code_off + count > bytes.size() || grid_off + count * 2u > bytes.size()) {
        return std::unexpected(Str{"area map bundle section offsets exceed buffer size"});
    }

    FieldMapGrid grid(width, height, 0, 0u);
    grid.m_scroll_seat = scroll_seat;
    const bool has_heights = height_off + count <= bytes.size() && height_off < bytes.size();
    for (usize i = 0u; i < count; ++i) {
        FieldTile& t = grid.m_tiles[i];
        for (usize c = 0u; c < 4u; ++c) {
            t.corners[c] = static_cast<i8>(std::to_integer<u8>(bytes[kBundleHeaderBytes + i * 4u + c]));
        }
        t.code = std::to_integer<u8>(bytes[code_off + i]);
        t.grid = ::core::LoadLe<u16>(bytes.data() + grid_off + i * 2u);
        if (has_heights) {
            t.height_offset = static_cast<i8>(std::to_integer<u8>(bytes[height_off + i]));
        }
    }
    return grid;
}

void FieldMapGrid::Resize(u8 width, u8 height, i8 flat_corner_height, u8 default_code) {
    m_width = width;
    m_height = height;
    m_tiles.assign(static_cast<usize>(width) * static_cast<usize>(height),
                   FieldTile{
                       .corners = {flat_corner_height, flat_corner_height, flat_corner_height, flat_corner_height},
                       .code = default_code,
                       .grid = 1u,
                       .height_offset = 0,
                   });
}

FieldTile* FieldMapGrid::TileAt(i32 cell_x, i32 cell_y) noexcept {
    if (!InBounds(cell_x, cell_y)) return nullptr;
    return &m_tiles[static_cast<usize>(cell_y) * static_cast<usize>(m_width) + static_cast<usize>(cell_x)];
}

const FieldTile* FieldMapGrid::TileAt(i32 cell_x, i32 cell_y) const noexcept {
    if (!InBounds(cell_x, cell_y)) return nullptr;
    return &m_tiles[static_cast<usize>(cell_y) * static_cast<usize>(m_width) + static_cast<usize>(cell_x)];
}

u8 FieldMapGrid::GetCellCode(i32 cell_x, i32 cell_y) const noexcept {
    const FieldTile* tile = TileAt(cell_x, cell_y);
    return tile != nullptr ? tile->code : 0u;
}

void FieldMapGrid::SetCellCode(i32 cell_x, i32 cell_y, u8 code) noexcept {
    if (FieldTile* tile = TileAt(cell_x, cell_y)) tile->code = code;
}

u16 FieldMapGrid::GetGridValue(i32 cell_x, i32 cell_y) const noexcept {
    const FieldTile* tile = TileAt(cell_x, cell_y);
    return tile != nullptr ? tile->grid : 0u;
}

void FieldMapGrid::SetHeightOffset(i32 cell_x, i32 cell_y, i8 offset) noexcept {
    if (FieldTile* tile = TileAt(cell_x, cell_y)) tile->height_offset = offset;
}

i16 FieldMapGrid::SampleHeight(i32 x_fixed, i32 y_fixed, bool offset_enabled) const noexcept {
    const i32 width = static_cast<i32>(m_width);
    const i32 height = static_cast<i32>(m_height);
    const i32 whole_x = FixInt(x_fixed);
    const i32 whole_y = FixInt(y_fixed);
    if (whole_x < 0 || whole_x >= width || whole_y < 0 || whole_y >= height) return 0;

    const i32 sx = x_fixed & ~0x7FFF;
    const i32 sy = y_fixed & ~0x7FFF;
    const usize col = static_cast<usize>(FixInt(sx));
    const usize row = static_cast<usize>(FixInt(sy));
    const usize row_start = row * static_cast<usize>(width);
    const FieldTile& t0 = m_tiles[row_start + col];

    if (((static_cast<u32>(sx) | static_cast<u32>(sy)) & kCoordFracMask) == 0u) {
        const i32 lift = offset_enabled ? static_cast<i32>(t0.height_offset) : 0;
        return static_cast<i16>((static_cast<i32>(t0.corners[1u]) + lift + static_cast<i32>(t0.corners[2u]) + lift) *
                                16);
    }

    if (IsHalfCellOob(sx, sy, whole_x, whole_y, width, height)) return 0;

    const u16 fx = static_cast<u16>(sx);
    const u16 fy = static_cast<u16>(sy);
    std::array<i8, 4u> corner{};
    if (fx != fy) {
        if (fx != 0u) {
            const FieldTile& t1 = m_tiles[row_start + col + 1u];
            corner[0u] = LiftedCorner(t0, 1u, offset_enabled);
            corner[1u] = LiftedCorner(t0, 3u, offset_enabled);
            corner[2u] = LiftedCorner(t1, 0u, offset_enabled);
            corner[3u] = LiftedCorner(t1, 2u, offset_enabled);
        } else {
            const FieldTile& tb = m_tiles[row_start + static_cast<usize>(width) + col];
            corner[0u] = LiftedCorner(t0, 2u, offset_enabled);
            corner[1u] = LiftedCorner(t0, 3u, offset_enabled);
            corner[2u] = LiftedCorner(tb, 0u, offset_enabled);
            corner[3u] = LiftedCorner(tb, 1u, offset_enabled);
        }
        const i32 upper = static_cast<i32>(corner[0u]) + static_cast<i32>(corner[1u]);
        const i32 lower = static_cast<i32>(corner[2u]) + static_cast<i32>(corner[3u]);
        return static_cast<i16>((lower < upper ? upper : lower) * 16);
    }

    const FieldTile& t1 = m_tiles[row_start + col + 1u];
    const FieldTile& tb = m_tiles[row_start + static_cast<usize>(width) + col];
    const FieldTile& tn = m_tiles[row_start + static_cast<usize>(width) + col + 1u];
    corner[0u] = LiftedCorner(t0, 3u, offset_enabled);
    corner[1u] = LiftedCorner(t1, 2u, offset_enabled);
    corner[2u] = LiftedCorner(tn, 0u, offset_enabled);
    corner[3u] = LiftedCorner(tb, 1u, offset_enabled);

    i8 best = corner[0u];
    if (corner[0u] >= corner[1u] && corner[0u] >= corner[2u] && corner[0u] >= corner[3u]) {
        best = corner[0u];
    } else if (corner[1u] >= corner[2u] && corner[1u] >= corner[3u]) {
        best = corner[1u];
    } else if (corner[2u] < corner[3u]) {
        best = corner[3u];
    } else {
        best = corner[2u];
    }
    return static_cast<i16>(static_cast<i32>(best) * 32);
}

i16 FieldMapGrid::SampleHeightStep(i32 x_fixed, i32 y_fixed, u8 facing_mode, bool offset_enabled,
                                   bool& out_is_step) const noexcept {
    const i32 width = static_cast<i32>(m_width);
    const i32 height = static_cast<i32>(m_height);
    const i32 whole_x = FixInt(x_fixed);
    const i32 whole_y = FixInt(y_fixed);
    if (whole_x < 0 || whole_x >= width || whole_y < 0 || whole_y >= height) {
        out_is_step = false;
        return 0;
    }

    const i32 sx = x_fixed & ~0x7FFF;
    const i32 sy = y_fixed & ~0x7FFF;
    const usize col = static_cast<usize>(FixInt(sx));
    const usize row = static_cast<usize>(FixInt(sy));
    const usize row_start = row * static_cast<usize>(width);
    const FieldTile& t0 = m_tiles[row_start + col];

    if (((static_cast<u32>(sx) | static_cast<u32>(sy)) & kCoordFracMask) == 0u) {
        out_is_step = false;
        const i32 lift = offset_enabled ? static_cast<i32>(t0.height_offset) : 0;
        return static_cast<i16>((static_cast<i32>(t0.corners[1u]) + lift + static_cast<i32>(t0.corners[2u]) + lift) *
                                16);
    }

    if (IsHalfCellOob(sx, sy, whole_x, whole_y, width, height)) {
        out_is_step = false;
        return 0;
    }

    const u16 fx = static_cast<u16>(sx);
    const u16 fy = static_cast<u16>(sy);
    std::array<i8, 4u> corner{};
    if (fx != fy) {
        if (fx != 0u) {
            const FieldTile& t1 = m_tiles[row_start + col + 1u];
            corner[0u] = LiftedCorner(t0, 1u, offset_enabled);
            corner[1u] = LiftedCorner(t0, 3u, offset_enabled);
            corner[2u] = LiftedCorner(t1, 0u, offset_enabled);
            corner[3u] = LiftedCorner(t1, 2u, offset_enabled);
        } else {
            const FieldTile& tb = m_tiles[row_start + static_cast<usize>(width) + col];
            corner[0u] = LiftedCorner(t0, 2u, offset_enabled);
            corner[1u] = LiftedCorner(t0, 3u, offset_enabled);
            corner[2u] = LiftedCorner(tb, 0u, offset_enabled);
            corner[3u] = LiftedCorner(tb, 1u, offset_enabled);
        }
        if (corner[0u] == corner[2u] && corner[1u] == corner[3u]) {
            out_is_step = false;
            return static_cast<i16>((static_cast<i32>(corner[0u]) + static_cast<i32>(corner[1u])) * 16);
        }
        out_is_step = true;
        const i32 upper = static_cast<i32>(corner[0u]) + static_cast<i32>(corner[1u]);
        const i32 lower = static_cast<i32>(corner[2u]) + static_cast<i32>(corner[3u]);
        return static_cast<i16>(std::abs(upper - lower) * 16);
    }

    const FieldTile& t1 = m_tiles[row_start + col + 1u];
    const FieldTile& tb = m_tiles[row_start + static_cast<usize>(width) + col];
    const FieldTile& tn = m_tiles[row_start + static_cast<usize>(width) + col + 1u];
    corner[0u] = LiftedCorner(t0, 3u, offset_enabled);
    corner[1u] = LiftedCorner(t1, 2u, offset_enabled);
    corner[2u] = LiftedCorner(tn, 0u, offset_enabled);
    corner[3u] = LiftedCorner(tb, 1u, offset_enabled);
    if (corner[0u] == corner[1u] && corner[0u] == corner[2u] && corner[0u] == corner[3u]) {
        out_is_step = false;
        return static_cast<i16>(static_cast<i32>(corner[0u]) * 32);
    }
    out_is_step = true;
    const u32 side = static_cast<u32>(facing_mode >> 1u) & 3u;
    if ((facing_mode & 1u) != 0u) {
        i8 top = corner[side];
        if (corner[side] < corner[(side + 1u) & 3u]) top = corner[(side + 1u) & 3u];
        const i32 drop = static_cast<i32>(top) - static_cast<i32>(corner[(side + 2u) & 3u]);
        return static_cast<i16>(std::abs(drop) * 32);
    }
    const i32 drop = static_cast<i32>(corner[side]) - static_cast<i32>(corner[(side + 2u) & 3u]);
    return static_cast<i16>(std::abs(drop) * 32);
}

bool FieldMapGrid::IsCellBlocked(i32 cell_x, i32 cell_y) const noexcept {
    const u8 code_type = GetCellCode(cell_x, cell_y) & 0xF0u;
    switch (code_type) {
    case 0x10u:
    case 0x20u:
    case 0x30u:
    case 0x40u:
    case 0x50u:
    case 0xA0u:
    case 0xB0u:
    case 0xF0u:
        return true;
    default:
        return false;
    }
}

bool FieldMapGrid::IsStepTooHigh(i32 x_fixed, i32 y_fixed, u8 facing, bool offset_enabled) const noexcept {
    bool is_step = false;
    const i16 h = SampleHeightStep(x_fixed, y_fixed, facing & 7u, offset_enabled, is_step);
    return is_step && h > kMaxWalkStepRise;
}

bool FieldMapGrid::TestMapCells(i32 x_fixed, i32 y_fixed, bool wide, u8 wanted_code,
                                bool mask_high_nibble) const noexcept {
    const i32 x = FixInt(x_fixed);
    const i32 y = FixInt(y_fixed);
    const auto read = [&](i32 cx, i32 cy) noexcept -> u8 {
        const u8 c = GetCellCode(cx, cy);
        return mask_high_nibble ? static_cast<u8>(c & 0xF0u) : c;
    };
    const bool fx = FixFrac(x_fixed) != 0u;
    const bool fy = FixFrac(y_fixed) != 0u;

    if (!wide) {
        if (read(x, y) != wanted_code) return false;
        if (fx && read(x + 1, y) != wanted_code) return false;
        if (fy && read(x, y + 1) != wanted_code) return false;
        if (fx && fy && read(x + 1, y + 1) != wanted_code) return false;
        return true;
    }

    if (read(x, y) != wanted_code || read(x + 1, y) != wanted_code || read(x, y + 1) != wanted_code ||
        read(x + 1, y + 1) != wanted_code) {
        return false;
    }
    if (!fx && (read(x - 1, y) != wanted_code || read(x - 1, y + 1) != wanted_code)) return false;
    if (!fy && (read(x, y - 1) != wanted_code || read(x + 1, y - 1) != wanted_code)) return false;
    if (!fx && !fy && read(x - 1, y - 1) != wanted_code) return false;
    return true;
}

bool FieldMapGrid::CellTestCornersClear(i32 x_fixed, i32 y_fixed, bool wide, u8 wanted_code,
                                        bool mask_high_nibble) const noexcept {
    const i32 x = FixInt(x_fixed);
    const i32 y = FixInt(y_fixed);
    const auto read_norm = [&](i32 cx, i32 cy, bool apply_split_norm) noexcept -> u8 {
        u8 c = GetCellCode(cx, cy);
        if (apply_split_norm && (c & 0xF0u) == 0x20u) c &= 0x21u;
        if (mask_high_nibble) c &= 0xF0u;
        return c;
    };
    const bool fx = FixFrac(x_fixed) != 0u;
    const bool fy = FixFrac(y_fixed) != 0u;

    if (!wide) {
        if (read_norm(x, y, true) == wanted_code) return false;
        if (fx && read_norm(x + 1, y, true) == wanted_code) return false;
        if (fy && read_norm(x, y + 1, true) == wanted_code) return false;
        if (fx && fy && read_norm(x + 1, y + 1, true) == wanted_code) return false;
        return true;
    }

    if (read_norm(x, y, true) == wanted_code || read_norm(x + 1, y, true) == wanted_code ||
        read_norm(x, y + 1, true) == wanted_code || read_norm(x + 1, y + 1, true) == wanted_code) {
        return false;
    }
    if (!fx && (read_norm(x - 1, y, true) == wanted_code || read_norm(x - 1, y + 1, true) == wanted_code)) {
        return false;
    }
    if (!fy && (read_norm(x, y - 1, true) == wanted_code || read_norm(x + 1, y - 1, true) == wanted_code)) {
        return false;
    }
    if (!fx && !fy && read_norm(x - 1, y - 1, false) == wanted_code) return false;
    return true;
}

bool FieldMapGrid::TestPlacementCellsBlocked(i32 x_fixed, i32 y_fixed, bool wide, bool offset_enabled) const noexcept {
    for (const u8 code : kPlacementBlockedHighNibbles) {
        if (!CellTestCornersClear(x_fixed, y_fixed, wide, code, true)) return true;
    }
    if (!CellTestCornersClear(x_fixed, y_fixed, wide, 0x10u, false)) return true;
    if (!offset_enabled && !CellTestCornersClear(x_fixed, y_fixed, wide, 0x11u, false)) return true;
    if (!CellTestCornersClear(x_fixed, y_fixed, wide, 0x20u, false) &&
        !CellTestCornersClear(x_fixed, y_fixed, wide, 0x21u, false)) {
        return true;
    }
    if (!CellTestCornersClear(x_fixed, y_fixed, wide, 0xC0u, false) &&
        !CellTestCornersClear(x_fixed, y_fixed, wide, 0xA0u, true)) {
        return true;
    }
    return !CellTestCornersClear(x_fixed, y_fixed, wide, 0xA2u, false);
}

bool FieldMapGrid::TestPlacementBlocked(i32 x_fixed, i32 y_fixed, bool wide, i16 probe_z, bool offset_enabled,
                                        const ActorOverlapPredicate& actor_overlap) const noexcept {
    if (TestPlacementCellsBlocked(x_fixed, y_fixed, wide, offset_enabled)) return true;

    const auto step_blocked = [&](i32 px, i32 py, u8 dir) noexcept -> bool {
        bool is_step = false;
        const i16 h = SampleHeightStep(px, py, dir, offset_enabled, is_step);
        return h >= (kMaxWalkStepRise + 1) && is_step;
    };

    const bool fx = FixFrac(x_fixed) != 0u;
    const bool fy = FixFrac(y_fixed) != 0u;

    if (!wide) {
        if (fx && step_blocked(x_fixed, y_fixed, static_cast<u8>(Facing::Right))) return true;
        if (fy && step_blocked(x_fixed, y_fixed, static_cast<u8>(Facing::Down))) return true;
        if (fx && fy && step_blocked(x_fixed, y_fixed, static_cast<u8>(Facing::DownRight))) return true;
    } else {
        const i32 ix = FixInt(x_fixed);
        const i32 iy = FixInt(y_fixed);
        const auto half = [](i32 c) noexcept -> i32 {
            return static_cast<i32>((static_cast<u32>(c) << kCoordShift) | kCoordHalf);
        };
        const auto whole = [](i32 c) noexcept -> i32 { return static_cast<i32>(static_cast<u32>(c) << kCoordShift); };

        if (step_blocked(half(ix), half(iy), 4u)) return true;
        if (step_blocked(half(ix), whole(iy), 3u)) return true;
        if (step_blocked(whole(ix), half(iy), 5u)) return true;
        if (!fx) {
            if (step_blocked(half(ix - 1), whole(iy), 7u)) return true;
            if (step_blocked(half(ix - 1), whole(iy + 1), 7u)) return true;
            if (step_blocked(half(ix), whole(iy + 1), 7u)) return true;
            if (step_blocked(whole(ix - 1), half(iy), 1u)) return true;
            if (step_blocked(whole(ix + 1), half(iy), 1u)) return true;
        }
        if (!fy) {
            if (step_blocked(whole(ix), half(iy - 1), 1u)) return true;
            if (step_blocked(whole(ix + 1), half(iy - 1), 1u)) return true;
            if (step_blocked(whole(ix + 1), half(iy), 1u)) return true;
            if (step_blocked(half(ix), whole(iy - 1), 3u)) return true;
            if (step_blocked(half(ix), whole(iy + 1), 3u)) return true;
        }
        if (!fx && !fy && step_blocked(half(ix - 1), half(iy - 1), 0u)) return true;
    }

    const i32 ground_diff =
        std::abs(static_cast<i32>(SampleHeight(x_fixed, y_fixed, offset_enabled)) - static_cast<i32>(probe_z));
    if (ground_diff >= kPlacementHeightTolerance) return true;
    return actor_overlap ? actor_overlap(x_fixed, y_fixed, probe_z, wide) : false;
}

bool FieldMapGrid::TestRockCellBlocked(i32 cell_x, i32 cell_y, i32 rock_z) const noexcept {
    RockMapBridge bridge{this};
    const RockCollision rules{};
    return rules.cell_blocked(nullptr, RockCollision::CellQuery{
                                           .raw_x = cell_x,
                                           .raw_y = cell_y,
                                           .actor_z = rock_z,
                                           .context = &bridge,
                                           .grid = &RockMapBridge::Grid,
                                           .height_sample = &RockMapBridge::Height,
                                           .cell_code = &RockMapBridge::Code,
                                       });
}

bool FieldMapGrid::TestRockPointBlocked(i32 x_fixed, i32 y_fixed, i32 rock_z, i32 vel_x, i32 vel_y,
                                        u8 direction) const noexcept {
    RockMapBridge bridge{this};
    const RockCollision rules{};
    return rules.point_blocked(nullptr,
                               RockCollision::PointQuery{
                                   .x = x_fixed,
                                   .y = y_fixed,
                                   .actor_z = rock_z,
                                   .velocity_x = vel_x,
                                   .velocity_y = vel_y,
                                   .direction = direction,
                                   .context = &bridge,
                                   .height_probe = &RockMapBridge::Probe,
                                   .grid = &RockMapBridge::Grid,
                                   .height_sample = &RockMapBridge::Height,
                                   .cell_code = &RockMapBridge::Code,
                               },
                               rules);
}

Opt<PortalResolution> FieldMapGrid::ResolvePortalAtCell(i32 cell_x, i32 cell_y,
                                                        const sim_world::WorldFlagStore& flags) const noexcept {
    const u8 qx = static_cast<u8>(cell_x & 0xFF);
    const u8 qy = static_cast<u8>(cell_y & 0xFF);

    for (usize idx = m_portals.size(); idx > 0u; --idx) {
        const PortalExitSpec& link = m_portals[idx - 1u];
        bool matched = false;
        for (i32 i = static_cast<i32>(link.span) - 1; i >= 0; --i) {
            if (link.vertical_mode != 0u) {
                if (qx == link.cx && qy == static_cast<u8>(link.cy + i)) {
                    matched = true;
                    break;
                }
            } else if (qx == static_cast<u8>(link.cx + i) && qy == link.cy) {
                matched = true;
                break;
            }
        }
        if (!matched) continue;

        PortalResolution out{};
        if (link.target_area_id == 0xFFFFu) {
            if (link.choice_list_index >= m_conditional_exits.size()) return std::nullopt;
            const auto& list = m_conditional_exits[link.choice_list_index];
            if (list.empty()) return std::nullopt;
            const PortalConditionalChoice* picked = &list.back();
            for (const auto& ch : list) {
                if (flags.TestScenarioFlag(ch.flag_row, ch.flag_bit)) {
                    picked = &ch;
                    break;
                }
            }
            out.target_area_id = picked->area_id;
            out.dest_x_fixed = static_cast<i32>((static_cast<u32>(picked->x_raw) << 8u) & 0xFF8000u);
            out.dest_y_fixed = static_cast<i32>((static_cast<u32>(picked->y_raw) << 8u) & 0xFF8000u);
            out.entry_style = static_cast<u8>((static_cast<u32>(picked->facing) >> 4u) & 7u);
            out.dest_facing = static_cast<u8>(picked->facing & 0x8Fu);
        } else {
            out.target_area_id = link.target_area_id;
            out.dest_x_fixed = static_cast<i32>((static_cast<u32>(link.dest_x_raw) << 8u) & 0xFF8000u);
            out.dest_y_fixed = static_cast<i32>((static_cast<u32>(link.dest_y_raw) << 8u) & 0xFF8000u);
            out.entry_style = static_cast<u8>((static_cast<u32>(link.dest_facing) >> 4u) & 7u);
            out.dest_facing = static_cast<u8>(link.dest_facing & 0x8Fu);
        }
        out.is_world_map = sim_world::FindWorldMapRegion(out.target_area_id) < sim_world::kWorldMapRegionCount;
        return out;
    }
    return std::nullopt;
}

SearchPickupSpec* FieldMapGrid::FindPickupAt(i32 cell_x, i32 cell_y) noexcept {
    for (auto& p : m_pickups) {
        if (FixInt(p.x_fixed) == cell_x && FixInt(p.y_fixed) == cell_y) return &p;
    }
    return nullptr;
}

} // namespace bof3::sim_field
