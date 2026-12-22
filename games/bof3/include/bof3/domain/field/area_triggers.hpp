#pragma once

#include <bof3/domain/state/palette_fade.hpp>
#include <bof3/domain/state/record_io.hpp>
#include <bof3/domain/state/scenario_dispatch.hpp>
#include <bof3/domain/state/scene_entries.hpp>
#include <bof3/types.hpp>

namespace bof3::domain::field {

inline constexpr usize kAreaHookCount = 28u;
inline constexpr usize kAreaHookStride = 0x10u;
inline constexpr usize kAreaHookMapOffset = 0x00u;
inline constexpr usize kAreaHookHandlerOffset = 0x08u;

inline constexpr u32 kSceneFlagReturnPoint = 119u;
inline constexpr usize kSaveReturnPointPendingOffset = 0x772u;
inline constexpr usize kGameAreaRequestFlagsOffset = 0x02u;
inline constexpr usize kGameLeaderFacingOffset = 0x08u;
inline constexpr u8 kTriggerAnyFacing = 8u;
inline constexpr u8 kTriggerVerticalBit = 0x80u;
inline constexpr u8 kTriggerFacingMask = 0x0Fu;
inline constexpr usize kAreaTriggerStride = 5u;

inline constexpr u16 kAreaIdMomoTowerFirstFloor = 40u;
inline constexpr u16 kAreaIdMomoTowerTop = 48u;
inline constexpr u16 kAreaIdRelayPointAPlatform = 111u;
inline constexpr u16 kAreaIdCaerXhanLiftArea = 148u;
inline constexpr u16 kAreaIdMyriaStationWorkers = 167u;
inline constexpr u16 kAreaIdMyriaStationHeal = 169u;
inline constexpr u16 kAreaIdMyriaStationPlantRoom = 171u;
inline constexpr u16 kAreaIdMyriaStationAfterSamples = 173u;
inline constexpr u16 kAreaIdAdultCamp = 187u;

inline constexpr u8 kReturnPointRequestFlag = 0x40u;
inline constexpr u8 kReturnPointCellType = 1u;
inline constexpr u8 kReturnPointCellCode = 0xA1u;
inline constexpr i32 kReturnPointMinY = 0x107FFF;

inline constexpr usize kActorActionIndexOffset = 0xA4u;
inline constexpr usize kActionActorVars3Offset = 0x06u;

using AreaHookFn = i8 (*)(i32 x, i32 y, i32 offset, i32 area_id);
using TestFlagFn = i32 (*)(const u8* flags, u32 bit);
using CellCodeFn = u8 (*)(i32 x, i32 y);
using AreaChangeFn = void (*)(u16 area_id, i32 x, i32 y, i32 facing);
using ReturnHookArgFn = i8 (*)(i32 x, i32 y);
using ReturnHookNoArgFn = i8 (*)();
using AreaActionFn = void (*)(u8);

struct ReturnPointHooks {
    ReturnHookArgFn momo_first_floor = nullptr;
    ReturnHookArgFn momo_top = nullptr;
    ReturnHookArgFn relay_platform = nullptr;
    ReturnHookArgFn caer_xhan_lift = nullptr;
    ReturnHookArgFn myria_workers = nullptr;
    ReturnHookNoArgFn myria_heal = nullptr;
    ReturnHookNoArgFn myria_plant_room = nullptr;
    ReturnHookArgFn myria_after_samples = nullptr;
};

// Scans the 28-entry area hook table for the current area ID and dispatches its handler.
[[nodiscard]] inline i8 call_area(i32 handler_x, i32 handler_y, const u8* game_area, const u8* area_hooks) {
    const u16 current = state::read_at<u16>(game_area, state::kGameAreaIdOffset);
    for (usize count = 0; count < kAreaHookCount; ++count) {
        const usize offset = count * kAreaHookStride;
        const u8* row = area_hooks + offset;
        if (row[kAreaHookMapOffset] == current) {
            const auto fn = state::read_fn<AreaHookFn>(row + kAreaHookHandlerOffset);
            return fn(handler_x & 0xFFFF, handler_y & 0xFFFF, static_cast<i32>(offset), static_cast<i32>(current));
        }
    }
    return 0;
}

[[nodiscard]] inline bool matches_trigger_span(const u8* entry, u8 cell_x, u8 cell_y) noexcept {
    const u8 length = entry[4];
    const bool vertical = (entry[3] & kTriggerVerticalBit) != 0u;
    for (i32 j = static_cast<i32>(length) - 1; j >= 0; --j) {
        const u8 span_x = vertical ? entry[1] : static_cast<u8>(entry[1] + j);
        const u8 span_y = vertical ? static_cast<u8>(entry[2] + j) : entry[2];
        if (cell_x == span_x && cell_y == span_y) {
            return true;
        }
    }
    return false;
}

// Matches a 5-byte area trigger table against current area ID, cell (x, y), and leader facing.
[[nodiscard]] inline i8 find_area_trigger(const u8* entry, u8 count, u16 x, u16 y, const u8* game_area,
                                          const u8* game) noexcept {
    if (count == 0u) {
        return -1;
    }
    const u16 area_id = state::read_at<u16>(game_area, state::kGameAreaIdOffset);
    const u8 leader_facing = game[kGameLeaderFacingOffset];
    const u8 cell_x = static_cast<u8>(x);
    const u8 cell_y = static_cast<u8>(y);

    for (usize i = 0; i < count; ++i, entry += kAreaTriggerStride) {
        if (entry[4] == 0u || entry[0] != area_id) {
            continue;
        }
        if (!matches_trigger_span(entry, cell_x, cell_y)) {
            continue;
        }
        const u8 trigger_facing = static_cast<u8>(entry[3] & kTriggerFacingMask);
        if (trigger_facing == kTriggerAnyFacing || trigger_facing == leader_facing) {
            return static_cast<i8>(i);
        }
    }
    return -1;
}

// Checks whether the player stepped onto a pending return-point tile and requests the area change.
[[nodiscard]] inline bool test_return_point(i32 candidate_x, i32 candidate_y, const u8* game_area, u8* save_data,
                                            CellCodeFn cell_code, TestFlagFn test_flag, state::ClearFlagFn clear_flag,
                                            AreaChangeFn request_area_change) {
    if (state::read_at<u16>(game_area, state::kGameAreaIdOffset) == kAreaIdAdultCamp) {
        return false;
    }
    if (game_area[kGameAreaRequestFlagsOffset] != kReturnPointRequestFlag ||
        game_area[state::kGameAreaCellTypeOffset] != kReturnPointCellType) {
        return false;
    }
    const u8 code = cell_code(candidate_x >> 16, (candidate_y + 0x8000) >> 16);
    if (code != kReturnPointCellCode || candidate_y <= kReturnPointMinY) {
        return false;
    }
    u8* event_flags = save_data + state::kSaveSceneEventFlagsOffset;
    if (test_flag(event_flags, kSceneFlagReturnPoint) == 0) {
        return false;
    }
    save_data[kSaveReturnPointPendingOffset] = 0u;
    clear_flag(event_flags, kSceneFlagReturnPoint);
    request_area_change(state::read_at<u16>(save_data, state::kSaveReturnPointAreaIdOffset),
                        state::read_at<i32>(save_data, state::kSaveReturnPointXOffset),
                        state::read_at<i32>(save_data, state::kSaveReturnPointYOffset), state::kFacingDownRight);
    return true;
}

// Dispatches the area-specific return-point hook matching the current area ID.
[[nodiscard]] inline i8 run_return_point_hook(i32 handler_x, i32 handler_y, const u8* game_area,
                                              const ReturnPointHooks& hooks) {
    switch (state::read_at<u16>(game_area, state::kGameAreaIdOffset)) {
    case kAreaIdMomoTowerFirstFloor:
        return hooks.momo_first_floor(handler_x, handler_y);
    case kAreaIdMomoTowerTop:
        return hooks.momo_top(handler_x, handler_y);
    case kAreaIdRelayPointAPlatform:
        return hooks.relay_platform(handler_x, handler_y);
    case kAreaIdCaerXhanLiftArea:
        return hooks.caer_xhan_lift(handler_x, handler_y);
    case kAreaIdMyriaStationWorkers:
        return hooks.myria_workers(handler_x, handler_y);
    case kAreaIdMyriaStationHeal:
        return hooks.myria_heal();
    case kAreaIdMyriaStationPlantRoom:
        return hooks.myria_plant_room();
    case kAreaIdMyriaStationAfterSamples:
        return hooks.myria_after_samples(handler_x, handler_y);
    default:
        return 0;
    }
}

inline void run_area_action(const u8* self, const u8* current_actor, u8* work_actor, const u8* game_state,
                            AreaActionFn run_action) {
    const u8 flags = state::read_at<u8>(self, state::kFadeActorFlagsOffset);
    const u8 mode = state::read_at<u8>(self, kActionActorVars3Offset);
    const bool visible_dispatch = (flags & state::kActorFlagHidden) == 0u && (mode == 1u || mode == 3u || mode == 4u);
    const bool hidden_dispatch = (flags & state::kActorFlagHidden) != 0u && mode == 4u;
    const bool has_action = (state::read_at<u8>(current_actor, kActorActionIndexOffset) & 0x7Fu) != 0x7Fu;
    if (visible_dispatch || hidden_dispatch || has_action) {
        run_action(state::read_at<u8>(game_state, state::kGameLeaderCharIdOffset));
        return;
    }
    const u8 interaction = state::read_at<u8>(work_actor, state::kFadeActorInteractionFlagsOffset);
    state::write_at<u8>(work_actor, state::kFadeActorInteractionFlagsOffset,
                        static_cast<u8>(interaction & ~state::kActorInteractionPending));
}

} // namespace bof3::domain::field
