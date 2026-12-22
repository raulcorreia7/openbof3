#pragma once

#include <bof3/domain/field/layout.hpp>
#include <bof3/domain/state/record_io.hpp>
#include <bof3/types.hpp>

#include <cstring>

namespace bof3::domain::field {

using ReleaseCellPrimsFn = void (*)(void* cell);
using GetCellFn = void (*)(i32 row, i32 col, void* cell);
using GetScratchpadFn = u8* (*)(void);
using RotTransPersFn = i32 (*)(SVector* input, i32* sxy, i32* p, i32* flag);

[[nodiscard]] constexpr i32 wrap_next(i32 value, i32 limit) noexcept {
    return (value == limit - 1) ? 0 : value + 1;
}

[[nodiscard]] constexpr i32 wrap_prev(i32 value, i32 limit) noexcept {
    return (value != 0) ? value - 1 : limit - 1;
}

[[nodiscard]] inline i32 cell_get_code(const u8* area_map, const u8* map_bundle, i32 x, i32 y) noexcept {
    const u8* cell_codes = state::read_at<u8*>(area_map, kAreaMapCellCodesOffset);
    const i32 width = static_cast<i32>(map_bundle[kMapBundleWidthOffset]);
    const i32 index = static_cast<i32>(static_cast<i16>(y)) * width + static_cast<i32>(static_cast<i16>(x));
    return static_cast<i32>(cell_codes[index]);
}

inline void cell_reset_packet_lists(u8* packet_lists, u8 gfx_buffer_index) noexcept {
    const auto level = static_cast<usize>(gfx_buffer_index);
    for (i32 row = 0; row < kAreaCellGridRows; ++row) {
        const usize row_offset = static_cast<usize>(row) * kPacketListRowStride;
        for (i32 column = 0; column < 2; ++column) {
            const usize column_offset = level + static_cast<usize>(column) * 2u;
            u8* entry = packet_lists + row_offset + column_offset * kPacketListStride;
            state::write_at<void*>(entry, kPacketListTailOffset, entry);
            state::write_at<void*>(entry, 0u, nullptr);
        }
    }
}

inline void cell_sort_packets(u32* packets, u8 packet_count, GetScratchpadFn get_scratchpad) {
    const i32 count = static_cast<i32>(packet_count);
    for (i32 i = 0; i < count; ++i) {
        for (i32 j = i + 1; j < count; ++j) {
            const u32 current = packets[i];
            if ((packets[j] >> 16) < (current >> 16)) {
                state::write_at<u32>(get_scratchpad(), kScratchpadSwapWordOffset, current);
                packets[i] = packets[j];
                packets[j] = state::read_at<u32>(get_scratchpad(), kScratchpadSwapWordOffset);
            }
        }
    }
}

[[nodiscard]] inline u8* area_cell_ptr(u8* cells, i32 row, i32 col) noexcept {
    const usize index = static_cast<usize>(row) * static_cast<usize>(kAreaCellGridCols) + static_cast<usize>(col);
    return cells + index * kAreaCellStride;
}

inline void cell_load_column_next(u8* area_map, u8* cells, ReleaseCellPrimsFn release_prims, GetCellFn get_cell) {
    const i32 rotated_column =
        wrap_next(static_cast<i32>(state::read_at<i16>(area_map, kAreaMapGridColumnOffset)), kAreaCellGridCols);
    i32 grid_row = static_cast<i32>(state::read_at<i16>(area_map, kAreaMapGridRowOffset));
    for (i32 row = 0; row < kAreaCellGridRows; ++row) {
        grid_row = wrap_next(grid_row, kAreaCellGridRows);
        u8* cell = area_cell_ptr(cells, grid_row, rotated_column);
        release_prims(cell);
        get_cell(row, kAreaCellGridCols, cell);
    }
    state::write_at<i16>(area_map, kAreaMapGridColumnOffset, static_cast<i16>(rotated_column));
    state::write_at<i16>(area_map, kAreaMapTileOriginXOffset,
                         static_cast<i16>(state::read_at<i16>(area_map, kAreaMapTileOriginXOffset) + 1));
    state::write_at<i16>(area_map, kAreaMapTileOriginYOffset,
                         static_cast<i16>(state::read_at<i16>(area_map, kAreaMapTileOriginYOffset) - 1));
}

inline void cell_load_column_prev(u8* area_map, u8* cells, ReleaseCellPrimsFn release_prims, GetCellFn get_cell) {
    i32 row = static_cast<i32>(state::read_at<i16>(area_map, kAreaMapGridRowOffset));
    const i32 col = static_cast<i32>(state::read_at<i16>(area_map, kAreaMapGridColumnOffset));
    for (i32 index = 0; index < kAreaCellGridRows; ++index) {
        row = wrap_next(row, kAreaCellGridRows);
        u8* cell = area_cell_ptr(cells, row, col);
        release_prims(cell);
        get_cell(index, -1, cell);
    }
    state::write_at<i16>(area_map, kAreaMapGridColumnOffset, static_cast<i16>(wrap_prev(col, kAreaCellGridCols)));
    state::write_at<i16>(area_map, kAreaMapTileOriginXOffset,
                         static_cast<i16>(state::read_at<i16>(area_map, kAreaMapTileOriginXOffset) - 1));
    state::write_at<i16>(area_map, kAreaMapTileOriginYOffset,
                         static_cast<i16>(state::read_at<i16>(area_map, kAreaMapTileOriginYOffset) + 1));
}

inline void cell_load_rows_next(u8* area_map, u8* cells, ReleaseCellPrimsFn release_prims, GetCellFn get_cell) {
    for (i32 row = 0; row < 2; ++row) {
        const i32 grid_row =
            wrap_next(static_cast<i32>(state::read_at<i16>(area_map, kAreaMapGridRowOffset)), kAreaCellGridRows);
        i32 rotated_column = static_cast<i32>(state::read_at<i16>(area_map, kAreaMapGridColumnOffset));
        for (i32 col = 0; col < kAreaCellGridCols; ++col) {
            rotated_column = wrap_next(rotated_column, kAreaCellGridCols);
            u8* cell = area_cell_ptr(cells, grid_row, rotated_column);
            release_prims(cell);
            get_cell(row + kAreaCellGridRows, col, cell);
        }
        state::write_at<i16>(area_map, kAreaMapGridRowOffset, static_cast<i16>(grid_row));
    }
    state::write_at<i16>(area_map, kAreaMapTileOriginXOffset,
                         static_cast<i16>(state::read_at<i16>(area_map, kAreaMapTileOriginXOffset) + 1));
    state::write_at<i16>(area_map, kAreaMapTileOriginYOffset,
                         static_cast<i16>(state::read_at<i16>(area_map, kAreaMapTileOriginYOffset) + 1));
}

inline void cell_load_rows_prev(u8* area_map, u8* cells, ReleaseCellPrimsFn release_prims, GetCellFn get_cell) {
    for (i32 i = 0; i < 2; ++i) {
        i32 rotated_column = static_cast<i32>(state::read_at<i16>(area_map, kAreaMapGridColumnOffset));
        const i32 grid_row = static_cast<i32>(state::read_at<i16>(area_map, kAreaMapGridRowOffset));
        for (i32 col = 0; col < kAreaCellGridCols; ++col) {
            rotated_column = wrap_next(rotated_column, kAreaCellGridCols);
            u8* cell = area_cell_ptr(cells, grid_row, rotated_column);
            release_prims(cell);
            get_cell(i == 0 ? -2 : -3, col, cell);
        }
        state::write_at<i16>(area_map, kAreaMapGridRowOffset, static_cast<i16>(wrap_prev(grid_row, kAreaCellGridRows)));
    }
    state::write_at<i16>(area_map, kAreaMapTileOriginXOffset,
                         static_cast<i16>(state::read_at<i16>(area_map, kAreaMapTileOriginXOffset) - 1));
    state::write_at<i16>(area_map, kAreaMapTileOriginYOffset,
                         static_cast<i16>(state::read_at<i16>(area_map, kAreaMapTileOriginYOffset) - 1));
}

inline u16* project_position(u16* out, i32 pos_x, i32 pos_y, i32 view_height, RotTransPersFn rot_trans_pers) {
    SVector input{
        .vx = static_cast<i16>((pos_x >> 9) - kAreaCellOrigin),
        .vy = static_cast<i16>((pos_y >> 9) - kAreaCellOrigin),
        .vz = static_cast<i16>(-(view_height >> 16) / 2),
        .pad = 0,
    };
    i32 sxy = 0;
    i32 p = 0;
    i32 flag = 0;
    (void)rot_trans_pers(&input, &sxy, &p, &flag);
    std::memcpy(out, &sxy, sizeof(sxy));
    return out;
}

} // namespace bof3::domain::field
