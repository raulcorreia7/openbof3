#pragma once

#include <bof3/domain/battle/return_to_field.hpp>
#include <bof3/domain/field/area_triggers.hpp>
#include <bof3/domain/field/camera_motion.hpp>
#include <bof3/domain/state/palette_fade.hpp>
#include <bof3/domain/state/record_io.hpp>
#include <bof3/domain/state/scenario_dispatch.hpp>
#include <bof3/domain/state/scene_entries.hpp>
#include <bof3/domain/state/scene_events.hpp>

namespace bof3::state_mode_ops {

using domain::battle::BuildPartyFn;
using domain::battle::EncounterRollFn;
using domain::battle::HeightSampleFn;
using domain::battle::kAreaCameraScrollXOffset;
using domain::battle::kAreaCameraScrollYOffset;
using domain::battle::kBattleEncounterOffset;
using domain::battle::kBattleEncRandom;
using domain::battle::kBattleOptKeepBgm;
using domain::battle::kBattleOptKeepScroll;
using domain::battle::kBattleOutcomeOptionsOffset;
using domain::battle::kBattleOutcomeResultOffset;
using domain::battle::kBattleResultNoBgm;
using domain::battle::kBgmNone;
using domain::battle::kBgmTrackSepSlotOffset;
using domain::battle::kBgmTrackSequenceOffset;
using domain::battle::kBgmTrackStride;
using domain::battle::kGameModeField;
using domain::battle::kGameRequestIdle;
using domain::battle::kGfxLayerFieldScene;
using domain::battle::kPartyOrderField;
using domain::battle::kSndSeqStateSize;
using domain::battle::ReadyFn;
using domain::battle::restore_field_bgm;
using domain::battle::return_from_battle;
using domain::battle::ReturnFromBattleContext;
using domain::battle::ScrollAdvanceFn;
using domain::battle::SepReplayFn;
using domain::battle::SeqFadeInFn;
using domain::battle::SeqSetVolFn;
using domain::battle::SetStepsFn;
using domain::field::AreaActionFn;
using domain::field::camera_look_update;
using domain::field::kActorActionIndexOffset;
using domain::field::kCameraRestAngleVx;
using domain::field::kCameraRestAngleVz;
using domain::field::kSysThread0RequestOffset;
using domain::field::kSysThread0StateOffset;
using domain::field::kSysThread0SubstateOffset;
using domain::field::run_area_action;
using domain::state::AllocFadeFn;
using domain::state::fade_slot_ptr;
using domain::state::fade_start_black;
using domain::state::fade_start_white;
using domain::state::fade_update_black;
using domain::state::fade_update_white;
using domain::state::FairyEntryContext;
using domain::state::FlagFn;
using domain::state::FreeFadeFn;
using domain::state::guard_and_dispatch_fade;
using domain::state::ItemCountFn;
using domain::state::kActorFlagHidden;
using domain::state::kActorInteractionFadeBlack;
using domain::state::kActorInteractionFadeWhite;
using domain::state::kActorInteractionPending;
using domain::state::kAreaDaunaMineBais;
using domain::state::kAreaDaunaMineIntro;
using domain::state::kAreaDaunaMineZombieDragon;
using domain::state::kAreaEntryMapLoading;
using domain::state::kAreaWalkEntryPending;
using domain::state::kColorChannelMax;
using domain::state::kFacingDown;
using domain::state::kFacingDownRight;
using domain::state::kFacingUp;
using domain::state::kFadeStepHandlerCount;
using domain::state::kFadeStepStart;
using domain::state::kFadeStepUpdate;
using domain::state::kGameMember0PosXOffset;
using domain::state::kGameMember0PosYOffset;
using domain::state::kGameRequestMessage;
using domain::state::kItemCategoryItem;
using domain::state::kItemFaerieTiara;
using domain::state::kPaletteFadeCount;
using domain::state::kPaletteFadeOffsetBOffset;
using domain::state::kPaletteFadeOffsetGOffset;
using domain::state::kPaletteFadeOffsetROffset;
using domain::state::kPaletteFadeStride;
using domain::state::kPaletteFadeTargetOffset;
using domain::state::kSaveBgmIdOffset;
using domain::state::kSaveReturnPointAreaIdOffset;
using domain::state::kSaveReturnPointXOffset;
using domain::state::kSaveReturnPointYOffset;
using domain::state::kSaveSceneEventFlagsOffset;
using domain::state::kSaveSceneEventModeOffset;
using domain::state::kSaveSceneEventSelectionOffset;
using domain::state::kSaveSceneEventStepOffset;
using domain::state::kSceneEventNone;
using domain::state::MineEntryContext;
using domain::state::read_at;
using domain::state::request_mine_destination;
using domain::state::RequestAreaChangeFn;
using domain::state::scene_run_mine_entry;
using domain::state::SetupPartyFn;
using domain::state::StartMessageFn;
using domain::state::TestFlagFn;
using domain::state::VoidFn;
using domain::state::world_map_run_fairy_entry;
using domain::state::write_at;

inline constexpr usize kActorFlagsOffset = domain::state::kFadeActorFlagsOffset;
inline constexpr usize kActorModeOffset = domain::state::kFadeActorModeOffset;
inline constexpr usize kActorVars0Offset = domain::state::kFadeActorVars0Offset;
inline constexpr usize kActorVars1Offset = domain::state::kFadeActorVars1Offset;
inline constexpr usize kActorVars3Offset = domain::field::kActionActorVars3Offset;
inline constexpr usize kActorInteractionFlagsOffset = domain::state::kFadeActorInteractionFlagsOffset;
inline constexpr usize kActorFadeSlotOffset = domain::state::kFadeActorSlotOffset;
inline constexpr usize kGameMember0CharIdOffset = domain::state::kGameLeaderCharIdOffset;
inline constexpr usize kAreaCameraAngleVxOffset = domain::field::kCameraAngleXOffset;
inline constexpr usize kAreaCameraAngleVzOffset = domain::field::kCameraAngleZOffset;
inline constexpr usize kSaveSceneEventTimerOffset = domain::state::kMineEventTimerOffset;

} // namespace bof3::state_mode_ops
