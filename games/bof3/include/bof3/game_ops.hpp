#pragma once

#include <bof3/domain/field/area_triggers.hpp>
#include <bof3/domain/state/boot_loader.hpp>
#include <bof3/domain/state/record_io.hpp>
#include <bof3/domain/state/scenario_dispatch.hpp>
#include <bof3/domain/state/scene_entries.hpp>
#include <bof3/domain/state/scene_events.hpp>

namespace bof3::game_ops {

using namespace domain::state;
using domain::field::AreaChangeFn;
using domain::field::AreaHookFn;
using domain::field::call_area;
using domain::field::CellCodeFn;
using domain::field::find_area_trigger;
using domain::field::kAreaHookCount;
using domain::field::kAreaHookHandlerOffset;
using domain::field::kAreaHookMapOffset;
using domain::field::kAreaHookStride;
using domain::field::kAreaIdAdultCamp;
using domain::field::kAreaIdCaerXhanLiftArea;
using domain::field::kAreaIdMomoTowerFirstFloor;
using domain::field::kAreaIdMomoTowerTop;
using domain::field::kAreaIdMyriaStationAfterSamples;
using domain::field::kAreaIdMyriaStationHeal;
using domain::field::kAreaIdMyriaStationPlantRoom;
using domain::field::kAreaIdMyriaStationWorkers;
using domain::field::kAreaIdRelayPointAPlatform;
using domain::field::kAreaTriggerStride;
using domain::field::kGameAreaRequestFlagsOffset;
using domain::field::kGameLeaderFacingOffset;
using domain::field::kReturnPointCellCode;
using domain::field::kReturnPointCellType;
using domain::field::kReturnPointMinY;
using domain::field::kReturnPointRequestFlag;
using domain::field::kSaveReturnPointPendingOffset;
using domain::field::kSceneFlagReturnPoint;
using domain::field::kTriggerAnyFacing;
using domain::field::kTriggerFacingMask;
using domain::field::kTriggerVerticalBit;
using domain::field::ReturnHookArgFn;
using domain::field::ReturnHookNoArgFn;
using domain::field::ReturnPointHooks;
using domain::field::run_return_point_hook;
using domain::field::test_return_point;
using domain::field::TestFlagFn;

inline constexpr usize kSaveSceneEventTimerOffset = kResetEventTimerOffset;

[[nodiscard]] inline u16 read_u16(const u8* ptr) noexcept {
    return read_at<u16>(ptr);
}

inline void write_u16(u8* ptr, u16 value) noexcept {
    write_at<u16>(ptr, 0u, value);
}

[[nodiscard]] inline i32 read_i32(const u8* ptr) noexcept {
    return read_at<i32>(ptr);
}

} // namespace bof3::game_ops
