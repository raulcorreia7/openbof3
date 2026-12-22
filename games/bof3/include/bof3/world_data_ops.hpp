#pragma once

#include <bof3/domain/battle/post_battle_progress.hpp>
#include <bof3/domain/field/camera_motion.hpp>
#include <bof3/domain/party/character_stats_rebuild.hpp>
#include <bof3/domain/party/layout.hpp>
#include <bof3/domain/state/boot_loader.hpp>
#include <bof3/domain/state/record_io.hpp>
#include <bof3/domain/state/scenario_dispatch.hpp>

namespace bof3::world_data_ops {

using domain::battle::advance_fairy_construction;
using domain::battle::count_empty_fairy_rooms;
using domain::battle::count_fairy_jobs_for_room;
using domain::battle::FairyProgressContext;
using domain::battle::kFairyCultureEventFlag;
using domain::battle::kFairyFirstBuildFlag;
using domain::battle::kFairyJobCount;
using domain::battle::kFairyJobStride;
using domain::battle::kFairyRoomCount;
using domain::battle::kFairyRoomStride;
using domain::battle::kSaveEmptyRoomCount0Offset;
using domain::battle::kSaveEmptyRoomCount1Offset;
using domain::battle::kSaveFairyCounterOffset;
using domain::battle::kSaveFairyCultureOffset;
using domain::battle::kSaveFairyJobBonusOffset;
using domain::battle::kSaveFairyJobProgressOffset;
using domain::battle::kSaveFairyJobsOffset;
using domain::battle::kSaveFairyJobSumOffset;
using domain::battle::kSaveFairyRoomLevelsOffset;
using domain::battle::kSaveFairyRoomsOffset;
using domain::battle::kSaveFairyRoomTimersOffset;
using domain::battle::kSaveMasterBattleStreakOffset;
using domain::battle::kScenarioAdultDauna;
using domain::battle::tick_empty_fairy_room_timers;
using domain::battle::update_post_battle_progress;
using domain::field::CameraUpdateContext;
using domain::field::direction_from_delta;
using domain::field::kAreaIdDesertMap;
using domain::field::kCameraBaseDepth;
using domain::field::kCameraScrollTileWrap;
using domain::field::step_camera_remainders;
using domain::field::update_camera;
using domain::party::apply_master_modifier;
using domain::party::char_apply_master;
using domain::party::char_preview_equip;
using domain::party::char_rebuild_stats;
using domain::party::kCharBaseOffset;
using domain::party::kCharFatigueOffset;
using domain::party::kCharIndexCount;
using domain::party::kCharInoculationsOffset;
using domain::party::kCharMasterIdOffset;
using domain::party::kCharStatsOffset;
using domain::party::kCharStatsSize;
using domain::party::kEquipPreviewHigher;
using domain::party::kEquipPreviewLower;
using domain::party::kGameNone;
using domain::party::kMasterModEnd;
using domain::party::kSaveCharactersOffset;
using domain::party::kStatsAccuracyOffset;
using domain::party::kStatsAgilityOffset;
using domain::party::kStatsCriticalOffset;
using domain::party::kStatsDefenseOffset;
using domain::party::kStatsEvasionOffset;
using domain::party::kStatsIntelligenceOffset;
using domain::party::kStatsMaxHpOffset;
using domain::party::kStatsPowerOffset;
using domain::party::kStatsReprisalOffset;
using domain::party::kStatsResistancesOffset;
using domain::party::kStatsSurpriseOffset;
using domain::party::RebuildStatsContext;
using domain::state::ExeLoadOps;
using domain::state::kSaveSceneEventFlagsOffset;
using domain::state::load_exe;
using domain::state::read_at;
using domain::state::wait_read_cd;
using domain::state::write_at;

inline constexpr usize kCharStride = domain::party::kCharacterStride;
inline constexpr usize kCharEquipWeaponOffset = domain::party::kCharWeaponOffset;
inline constexpr usize kCharEquipShieldOffset = domain::party::kCharShieldOffset;
inline constexpr usize kCharEquipHelmetOffset = domain::party::kCharHelmetOffset;
inline constexpr usize kCharEquipArmorOffset = domain::party::kCharArmorOffset;
inline constexpr usize kCharEquipAcc0Offset = domain::party::kCharAccessory0Offset;
inline constexpr usize kCharEquipAcc1Offset = domain::party::kCharAccessory1Offset;
inline constexpr usize kCharHpOffset = domain::party::kCharRebuildHpFieldOffset;

} // namespace bof3::world_data_ops
