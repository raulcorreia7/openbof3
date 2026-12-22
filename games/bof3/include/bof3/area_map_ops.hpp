#pragma once

#include <bof3/types.hpp>

#include <cstddef>
#include <cstdint>
#include <cstring>

namespace bof3::area_map {

// Fixed LP64 offsets verified against decomp headers and objdump -dr on slus_004_22 and emi+etc+game+00.
inline constexpr u32 kScratchpadBaseAddr = 0x1F800000u;
inline constexpr u32 kAreaMapBundleAddr = 0x80104000u;
inline constexpr std::size_t kScratchpadSwapWordOffset = 0x0Cu; // g_ScratchPad.cells.words[3]

inline constexpr std::size_t kMapBundleWidthOffset = 0x00u;     // u8 width
inline constexpr std::size_t kMapBundleScrollOffset = 0x1Eu;    // u16 scroll

inline constexpr std::size_t kAreaMapCellCodesOffset = 0x00u;   // u8* cell_codes
inline constexpr std::size_t kAreaMapTileOriginXOffset = 0x08u; // i16 tile_origin_x
inline constexpr std::size_t kAreaMapTileOriginYOffset = 0x0Au; // i16 tile_origin_y
inline constexpr std::size_t kAreaMapGridColumnOffset = 0x0Cu;  // i16 grid_column
inline constexpr std::size_t kAreaMapGridRowOffset = 0x0Eu;     // i16 grid_row

inline constexpr std::size_t kAreaCellStride = 0x04u;
inline constexpr i32 kAreaCellGridRows = 56;
inline constexpr i32 kAreaCellGridCols = 28;

inline constexpr std::size_t kPacketListStride = 0x10u;         // LP64 AreaCellPacketList (head + tail ptrs)
inline constexpr std::size_t kPacketListTailOffset = 0x08u;
inline constexpr std::size_t kPacketListBankCount = 6u;
inline constexpr std::size_t kPacketListRowStride = kPacketListStride * kPacketListBankCount; // 0x60

inline constexpr std::size_t kCameraAngleXOffset = 0x00u;       // u16/i16
inline constexpr std::size_t kCameraAngleYOffset = 0x02u;       // u16/i16
inline constexpr std::size_t kCameraAngleZOffset = 0x04u;       // u16/i16
inline constexpr std::size_t kCameraScrollXOffset = 0x30u;      // i32
inline constexpr std::size_t kCameraScrollYOffset = 0x34u;      // i32
inline constexpr std::size_t kCameraHeightOffset = 0x40u;       // i32

inline constexpr std::size_t kCameraMotionSpeedOffset = 0x06u;        // i16
inline constexpr std::size_t kCameraMotionHeightDeltaOffset = 0x08u;  // i16
inline constexpr std::size_t kCameraMotionMovingOffset = 0x0Au;       // u8
inline constexpr std::size_t kCameraMotionRefreshCountOffset = 0x0Bu; // u8

inline constexpr std::size_t kGameCurrentActorOffset = 0x3F0u;  // PartyMember* g_Game.current
inline constexpr std::size_t kActorPosZIntOffset = 0x3Eu;       // i16 pos.z.part.integer
inline constexpr std::size_t kSysThreadRequestOffset = 0x80u;   // u8 request
inline constexpr std::size_t kSysThreadWindowEffectOffset = 0x120u; // u16 active window effect

inline constexpr std::size_t kScrollModeOffset = 0x01u;         // u8 vars[0] / g_AreaScrollMode
inline constexpr std::size_t kScrollStepOffset = 0x02u;         // u8 vars[1] / g_AreaScrollStep
inline constexpr std::size_t kScrollVar0Offset = 0x03u;         // u8 vars[0] (base.vars[0] at +0x03)
inline constexpr std::size_t kScrollVar3Offset = 0x06u;         // u8 base.vars[3]
inline constexpr std::size_t kScrollDirectionOffset = 0x08u;    // u8 base.direction
inline constexpr std::size_t kScrollVelZOffset = 0x14u;         // i32 base.vel.z
inline constexpr std::size_t kScrollPosXOffset = 0x34u;         // i32 base.pos.x.fixed
inline constexpr std::size_t kScrollPosYOffset = 0x38u;         // i32 base.pos.y.fixed
inline constexpr std::size_t kScrollPosZIntOffset = 0x3Eu;      // i16 base.pos.z.part.integer
inline constexpr std::size_t kScrollScriptFlagsOffset = 0x88u;  // GameReset*
inline constexpr std::size_t kScrollScriptIndexOffset = 0x8Bu;  // u8 script_index
inline constexpr std::size_t kScrollMoveModeOffset = 0x8Cu;     // u8 move_mode
inline constexpr std::size_t kScrollScriptDirOffset = 0x8Du;    // u8 direction
inline constexpr std::size_t kScrollStepsOffset = 0x8Fu;        // u8 steps

inline constexpr std::size_t kActorCallbackIndexOffset = 0x8Au; // u8
inline constexpr std::size_t kActorMessageIdOffset = 0x8Cu;     // u16

inline constexpr std::size_t kCameraOrbitZOffset = 0x08u;       // i32 vz in VECTOR

inline constexpr u8 kSetupControlIf = 0xF0u;
inline constexpr u8 kSetupControlIfNot = 0xF1u;
inline constexpr u8 kSetupControlIfChain = 0xF4u;
inline constexpr u8 kSetupControlSetScenarioIdByte = 0xF9u;
inline constexpr u8 kSetupControlSetScenarioId = 0xFAu;

inline constexpr i32 kAreaCellOrigin = 0x4000;
inline constexpr i32 kAngleMask = 0x0FFF;
inline constexpr i32 kAngle45 = 512;
inline constexpr i32 kCameraOrbitBiasXOffset = 682; // 0x2AA

struct FacingOffset {
    i32 x = 0;
    i32 y = 0;
};

struct SVector {
    i16 vx = 0;
    i16 vy = 0;
    i16 vz = 0;
    i16 pad = 0;
};

using ReleaseCellPrimsFn = void (*)(void* cell);
using GetCellFn = void (*)(i32 row, i32 col, void* cell);
using ThreadWaitFn = void (*)(i32 frames);
using RunFrameFn = void (*)(void);
using SetupBranchFn = u8* (*)(u8* script);
using ReadScenarioIdFn = const i8* (*)(void);
using HeightSampleFn = i16 (*)(i32 x, i32 y);
using ScrollAdvanceFn = void (*)(i16 height);
using ClearMemberStateFn = void (*)(void* flags);
using GetScratchpadFn = u8* (*)(void);
using RotTransPersFn = i32 (*)(SVector* input, i32* sxy, i32* p, i32* flag);

[[nodiscard]] inline i16 read_i16(const u8* ptr) noexcept {
    i16 value = 0;
    std::memcpy(&value, ptr, sizeof(value));
    return value;
}

[[nodiscard]] inline u16 read_u16(const u8* ptr) noexcept {
    u16 value = 0u;
    std::memcpy(&value, ptr, sizeof(value));
    return value;
}

[[nodiscard]] inline i32 read_i32(const u8* ptr) noexcept {
    i32 value = 0;
    std::memcpy(&value, ptr, sizeof(value));
    return value;
}

[[nodiscard]] inline u32 read_u32(const u8* ptr) noexcept {
    u32 value = 0u;
    std::memcpy(&value, ptr, sizeof(value));
    return value;
}

inline void write_i16(u8* ptr, i16 value) noexcept {
    std::memcpy(ptr, &value, sizeof(value));
}

inline void write_u16(u8* ptr, u16 value) noexcept {
    std::memcpy(ptr, &value, sizeof(value));
}

inline void write_i32(u8* ptr, i32 value) noexcept {
    std::memcpy(ptr, &value, sizeof(value));
}

inline void write_u32(u8* ptr, u32 value) noexcept {
    std::memcpy(ptr, &value, sizeof(value));
}

inline void write_ptr(u8* ptr, void* value) noexcept {
    std::memcpy(ptr, &value, sizeof(value));
}

[[nodiscard]] inline u8* read_u8_ptr(const u8* ptr) noexcept {
    u8* value = nullptr;
    std::memcpy(&value, ptr, sizeof(value));
    return value;
}

[[nodiscard]] inline i32 cell_get_code(const u8* area_map, const u8* map_bundle, i32 x, i32 y) noexcept {
    const u8* cell_codes = read_u8_ptr(area_map + kAreaMapCellCodesOffset);
    const i32 width = static_cast<i32>(map_bundle[kMapBundleWidthOffset]);
    const i32 index = static_cast<i32>(static_cast<i16>(y)) * width + static_cast<i32>(static_cast<i16>(x));
    return static_cast<i32>(cell_codes[index]);
}

inline void scroll_advance(const u8* map_bundle, u8* area_camera, i16* tile_remainder_y,
                           u8* camera_motion, i16 height) noexcept {
    const u16 scroll_mode = read_u16(map_bundle + kMapBundleScrollOffset);
    const i32 prev_height = read_i32(area_camera + kCameraHeightOffset);
    if (scroll_mode == 0u) {
        const i32 delta = (static_cast<i32>(height) - prev_height) * 2;
        *tile_remainder_y = static_cast<i16>(static_cast<i32>(*tile_remainder_y) - delta);
    }
    write_i32(area_camera + kCameraHeightOffset, static_cast<i32>(height));
    camera_motion[kCameraMotionRefreshCountOffset] = 2u;
}

inline void cell_reset_packet_lists(u8* packet_lists, u8 gfx_buffer_index) noexcept {
    const std::size_t level = static_cast<std::size_t>(gfx_buffer_index);
    for (i32 row = 0; row < kAreaCellGridRows; ++row) {
        const std::size_t row_offset = static_cast<std::size_t>(row) * kPacketListRowStride;
        for (i32 column = 0; column < 2; ++column) {
            const std::size_t column_offset = level + static_cast<std::size_t>(column) * 2u;
            u8* entry = packet_lists + row_offset + column_offset * kPacketListStride;
            write_ptr(entry + kPacketListTailOffset, entry);
            write_ptr(entry, nullptr);
        }
    }
}

inline void cell_sort_packets(u32* packets, u8 packet_count, GetScratchpadFn get_scratchpad) {
    const i32 count = static_cast<i32>(packet_count);
    for (i32 i = 0; i < count; ++i) {
        for (i32 j = i + 1; j < count; ++j) {
            const u32 current = packets[i];
            if ((packets[j] >> 16) < (current >> 16)) {
                write_u32(get_scratchpad() + kScratchpadSwapWordOffset, current);
                packets[i] = packets[j];
                packets[j] = read_u32(get_scratchpad() + kScratchpadSwapWordOffset);
            }
        }
    }
}

inline void wait_window_effect(u32 wait_steps, const u8* sys_threads, ThreadWaitFn thread_wait, RunFrameFn run_frame) {
    const u8 force_update = static_cast<u8>(wait_steps);
    for (;;) {
        thread_wait(1);
        if (read_u16(sys_threads + kSysThreadWindowEffectOffset) == 0u && force_update == 0u) {
            thread_wait(1);
            break;
        }
        run_frame();
        if (read_u16(sys_threads + kSysThreadWindowEffectOffset) == 0u) {
            break;
        }
    }
}

[[nodiscard]] inline u8* run_setup_branch(u8* script, u16* script_scenario_id, SetupBranchFn run_if,
                                          SetupBranchFn run_if_not, SetupBranchFn run_if_chain,
                                          ReadScenarioIdFn read_scenario_id) {
    switch (script[0]) {
        case kSetupControlIf:
            return run_if(script + 1);
        case kSetupControlIfNot:
            return run_if_not(script + 1);
        case kSetupControlIfChain:
            return run_if_chain(script + 1);
        case kSetupControlSetScenarioIdByte:
            *script_scenario_id = static_cast<u16>(script[1]);
            return script + 2;
        case kSetupControlSetScenarioId: {
            const i8 scenario_id = *read_scenario_id();
            *script_scenario_id = static_cast<u16>(static_cast<i16>(scenario_id));
            return script + 1;
        }
        default:
            return script;
    }
}

[[nodiscard]] inline u8* area_cell_ptr(u8* cells, i32 row, i32 col) noexcept {
    const std::size_t index = static_cast<std::size_t>(row) * static_cast<std::size_t>(kAreaCellGridCols) +
                              static_cast<std::size_t>(col);
    return cells + index * kAreaCellStride;
}

inline void cell_load_column_next(u8* area_map, u8* cells, ReleaseCellPrimsFn release_prims, GetCellFn get_cell) {
    const i16 cur_col = read_i16(area_map + kAreaMapGridColumnOffset);
    const i32 rotated_column = (cur_col == kAreaCellGridCols - 1) ? 0 : static_cast<i32>(cur_col) + 1;
    i32 grid_row = static_cast<i32>(read_i16(area_map + kAreaMapGridRowOffset));
    for (i32 row = 0; row < kAreaCellGridRows; ++row) {
        grid_row = (grid_row == kAreaCellGridRows - 1) ? 0 : grid_row + 1;
        u8* cell = area_cell_ptr(cells, grid_row, rotated_column);
        release_prims(cell);
        get_cell(row, kAreaCellGridCols, cell);
    }
    write_i16(area_map + kAreaMapGridColumnOffset, static_cast<i16>(rotated_column));
    write_i16(area_map + kAreaMapTileOriginXOffset, static_cast<i16>(read_i16(area_map + kAreaMapTileOriginXOffset) + 1));
    write_i16(area_map + kAreaMapTileOriginYOffset, static_cast<i16>(read_i16(area_map + kAreaMapTileOriginYOffset) - 1));
}

inline void cell_load_column_prev(u8* area_map, u8* cells, ReleaseCellPrimsFn release_prims, GetCellFn get_cell) {
    i32 row = static_cast<i32>(read_i16(area_map + kAreaMapGridRowOffset));
    const i32 col = static_cast<i32>(read_i16(area_map + kAreaMapGridColumnOffset));
    for (i32 index = 0; index < kAreaCellGridRows; ++index) {
        row = (row == kAreaCellGridRows - 1) ? 0 : row + 1;
        u8* cell = area_cell_ptr(cells, row, col);
        release_prims(cell);
        get_cell(index, -1, cell);
    }
    const i16 next_col = (col != 0) ? static_cast<i16>(col - 1) : static_cast<i16>(kAreaCellGridCols - 1);
    write_i16(area_map + kAreaMapGridColumnOffset, next_col);
    write_i16(area_map + kAreaMapTileOriginXOffset, static_cast<i16>(read_i16(area_map + kAreaMapTileOriginXOffset) - 1));
    write_i16(area_map + kAreaMapTileOriginYOffset, static_cast<i16>(read_i16(area_map + kAreaMapTileOriginYOffset) + 1));
}

inline void cell_load_rows_next(u8* area_map, u8* cells, ReleaseCellPrimsFn release_prims, GetCellFn get_cell) {
    for (i32 row = 0; row < 2; ++row) {
        const i16 cur_row = read_i16(area_map + kAreaMapGridRowOffset);
        const i32 grid_row = (cur_row == kAreaCellGridRows - 1) ? 0 : static_cast<i32>(cur_row) + 1;
        i32 rotated_column = static_cast<i32>(read_i16(area_map + kAreaMapGridColumnOffset));
        for (i32 col = 0; col < kAreaCellGridCols; ++col) {
            rotated_column = (rotated_column == kAreaCellGridCols - 1) ? 0 : rotated_column + 1;
            u8* cell = area_cell_ptr(cells, grid_row, rotated_column);
            release_prims(cell);
            get_cell(row + kAreaCellGridRows, col, cell);
        }
        write_i16(area_map + kAreaMapGridRowOffset, static_cast<i16>(grid_row));
    }
    write_i16(area_map + kAreaMapTileOriginXOffset, static_cast<i16>(read_i16(area_map + kAreaMapTileOriginXOffset) + 1));
    write_i16(area_map + kAreaMapTileOriginYOffset, static_cast<i16>(read_i16(area_map + kAreaMapTileOriginYOffset) + 1));
}

inline void cell_load_rows_prev(u8* area_map, u8* cells, ReleaseCellPrimsFn release_prims, GetCellFn get_cell) {
    for (i32 i = 0; i < 2; ++i) {
        i32 rotated_column = static_cast<i32>(read_i16(area_map + kAreaMapGridColumnOffset));
        const i32 grid_row = static_cast<i32>(read_i16(area_map + kAreaMapGridRowOffset));
        for (i32 col = 0; col < kAreaCellGridCols; ++col) {
            rotated_column = (rotated_column == kAreaCellGridCols - 1) ? 0 : rotated_column + 1;
            u8* cell = area_cell_ptr(cells, grid_row, rotated_column);
            release_prims(cell);
            get_cell(i == 0 ? -2 : -3, col, cell);
        }
        const i16 next_row = (grid_row != 0) ? static_cast<i16>(grid_row - 1) : static_cast<i16>(kAreaCellGridRows - 1);
        write_i16(area_map + kAreaMapGridRowOffset, next_row);
    }
    write_i16(area_map + kAreaMapTileOriginXOffset, static_cast<i16>(read_i16(area_map + kAreaMapTileOriginXOffset) - 1));
    write_i16(area_map + kAreaMapTileOriginYOffset, static_cast<i16>(read_i16(area_map + kAreaMapTileOriginYOffset) - 1));
}

inline void height_sync_scroll(const u8* camera_motion, const u8* game, u8* sys_threads,
                               ScrollAdvanceFn advance_scroll) {
    if (camera_motion[kCameraMotionMovingOffset] != 0u) {
        return;
    }
    const u8* current = read_u8_ptr(game + kGameCurrentActorOffset);
    advance_scroll(read_i16(current + kActorPosZIntOffset));
    sys_threads[kSysThreadRequestOffset] = 0u;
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

inline void scroll_init_route(const u8* selector, u8* scroll_actor, void (*start_route)(u8)) {
    scroll_actor[kScrollVar3Offset] = static_cast<u8>(selector[0] >> 4);
    start_route(selector[1]);
}

inline void set_entity_callback(const u8* selector, u8* current_actor) noexcept {
    if (selector[1] != 0u) {
        current_actor[kActorCallbackIndexOffset] = selector[3];
        return;
    }
    const u16 message_id = static_cast<u16>(selector[3] | (static_cast<u16>(selector[2]) << 8));
    write_u16(current_actor + kActorMessageIdOffset, message_id);
}

inline void set_facing_offset_x(u8 route_index, u8* scroll_actor, u8* area_camera, u8* camera_motion,
                                const u8* route_speed_scale, const FacingOffset* facing_offsets,
                                HeightSampleFn height_sample) {
    const i16 base_speed = (route_index == 2u || route_index == 6u) ? 4 : 8;
    const u8 move_mode = scroll_actor[kScrollMoveModeOffset];
    const i32 speed_mul = static_cast<i32>(route_speed_scale[move_mode]);
    const i16 step = static_cast<i16>(base_speed * speed_mul);
    const i32 scale = 0x80 / static_cast<i32>(step);
    write_i16(camera_motion + kCameraMotionSpeedOffset, step);

    const i32 steps = static_cast<i32>(scroll_actor[kScrollStepsOffset]);
    const i32 x = read_i32(scroll_actor + kScrollPosXOffset) +
                  facing_offsets[route_index].x * speed_mul * scale * steps;
    write_i32(scroll_actor + kScrollPosXOffset, x);

    const i32 y = read_i32(scroll_actor + kScrollPosYOffset) +
                  facing_offsets[route_index].y * speed_mul * scale * steps;
    write_i32(area_camera + kCameraScrollXOffset, x);
    write_i32(scroll_actor + kScrollPosYOffset, y);
    write_i32(area_camera + kCameraScrollYOffset, y);

    const i32 height_delta = static_cast<i32>(height_sample(x, y)) -
                             static_cast<i32>(read_i16(scroll_actor + kScrollPosZIntOffset));
    const i32 divisor = (0x80 / static_cast<i32>(read_i16(camera_motion + kCameraMotionSpeedOffset))) * steps;
    write_i32(scroll_actor + kScrollVelZOffset, (height_delta << 16) / divisor);
    write_i16(camera_motion + kCameraMotionHeightDeltaOffset, 0);
}

inline void scroll_start_route(u8 route_index, u8* scroll_actor, const u8* area_camera,
                               ClearMemberStateFn clear_member_state, HeightSampleFn height_sample,
                               ScrollAdvanceFn advance_scroll) {
    clear_member_state(scroll_actor + kScrollScriptFlagsOffset);
    const i32 first = read_i32(area_camera + kCameraScrollXOffset);
    scroll_actor[kScrollMoveModeOffset] = 3u;
    scroll_actor[kScrollScriptIndexOffset] = route_index;
    scroll_actor[kScrollScriptDirOffset] = static_cast<u8>(scroll_actor[kScrollScriptDirOffset] | 0x80u);

    const i32 target_x = read_i32(area_camera + kCameraScrollXOffset);
    const i32 target_y = read_i32(area_camera + kCameraScrollYOffset);
    write_i32(scroll_actor + kScrollPosXOffset, target_x);
    write_i32(scroll_actor + kScrollPosYOffset, target_y);

    const i16 dist = height_sample(first, target_y);
    write_i16(scroll_actor + kScrollPosZIntOffset, dist);
    advance_scroll(dist);
    scroll_actor[kScrollModeOffset] = 1u;
    scroll_actor[kScrollStepOffset] = 0u;
    scroll_actor[kScrollVar0Offset] = 0u;
}

[[nodiscard]] constexpr i32 deg_to_angle(i32 degrees) noexcept {
    return (degrees * 4096) / 360;
}

[[nodiscard]] inline u8 camera_step_axis(u8* area_camera, const u8* camera_bias, u8* orbit_angle,
                                         std::size_t axis_offset, i16 bias_extra, i16 target, i8 step) noexcept {
    if (step != 0) {
        const i32 next_angle = static_cast<i32>(read_u16(area_camera + axis_offset)) + static_cast<i32>(step);
        write_u16(area_camera + axis_offset, static_cast<u16>(next_angle));
        if (step > 0) {
            if ((next_angle & kAngleMask) < static_cast<i32>(target)) {
                return 1u;
            }
        } else {
            if ((next_angle & kAngleMask) > static_cast<i32>(target)) {
                return 1u;
            }
        }
    }
    write_u16(area_camera + axis_offset, static_cast<u16>(target));
    const i32 coord = static_cast<i32>(read_u16(camera_bias + axis_offset)) + static_cast<i32>(bias_extra);
    write_u16(orbit_angle + axis_offset, static_cast<u16>(static_cast<i32>(target) + coord));
    return 0u;
}

inline bool camera_step_angle(i16 degrees, i8 duration, i32* remaining, u8* orbit_origin, u8* orbit_step,
                              u8* area_camera, const u8* scroll_actor, const u8* route_speed_scale) noexcept {
    if (*remaining == 0) {
        const u8 speed = route_speed_scale[scroll_actor[kScrollMoveModeOffset]];
        if (speed != 0u) {
            const u8 dir = scroll_actor[kScrollDirectionOffset];
            const u8 base_scale = (dir != 2u && dir != 6u) ? 8u : 4u;
            const u8 scale = static_cast<u8>(base_scale * speed);
            const i32 frames = static_cast<i32>(duration) * (128 / static_cast<i32>(scale));
            const u16 angle_z = read_u16(area_camera + kCameraAngleZOffset);
            write_i32(orbit_origin + kCameraOrbitZOffset, static_cast<i32>(static_cast<u32>(angle_z) << 16));
            *remaining = frames;
            const i32 delta = ((deg_to_angle(static_cast<i32>(degrees)) - static_cast<i32>(angle_z & 0x7FFu)) * 65536) /
                              frames;
            write_i32(orbit_step + kCameraOrbitZOffset, delta);
        } else {
            write_u16(area_camera + kCameraAngleZOffset, static_cast<u16>(deg_to_angle(static_cast<i32>(degrees))));
        }
    } else {
        *remaining -= 1;
        const i32 next = read_i32(orbit_origin + kCameraOrbitZOffset) + read_i32(orbit_step + kCameraOrbitZOffset);
        write_i32(orbit_origin + kCameraOrbitZOffset, next);
        write_u16(area_camera + kCameraAngleZOffset, static_cast<u16>(next >> 16));
    }
    return *remaining != 0;
}

} // namespace bof3::area_map
