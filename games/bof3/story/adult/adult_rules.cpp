// [bof3:adult.rules] Source: SCENA08..SCENA19 (emi/scenario/scena08..19 :: adult scenario rules)
#include <bof3/story/adult/desert_lift.hpp>
#include <bof3/story/adult/desert_oasis.hpp>
#include <bof3/story/adult/dragnier_surface.hpp>
#include <bof3/story/adult/fairy_dolphin.hpp>
#include <bof3/story/adult/gisshan_camp.hpp>
#include <bof3/story/adult/mine_dragon.hpp>
#include <bof3/story/adult/momo_tower.hpp>
#include <bof3/story/adult/ogre_road.hpp>
#include <bof3/story/adult/parch_shisu.hpp>
#include <bof3/story/adult/shisu_voyage.hpp>

namespace bof3::story {
namespace {
constexpr usize kVarSlot3 = 3u;
} // namespace
} // namespace bof3::story

namespace bof3::story::desert_lift {

void StepCaerXhanLiftRide(Host& h, const LiftOps& ops) noexcept {
    switch (h.cursor->sub_step) {
    case kSubLiftRideFadeIn:
        if (h.window_busy(h.user) == 0u) {
            const u8 slot = h.find_free_spawned(h.user);
            ops.set_actor_slot(h.user, slot);
            if (slot != kSlotNone) {
                ops.spawn_lift_actor(h.user, slot);
            }
            ops.wrap_lift_scroll(h.user);
            h.set_area_draw_flags(h.user, kAreaDrawAll);
            h.set_ui_mode(h.user, kUiFadeIn);
            h.cursor->sub_step = kSubLiftRideMsg;
        }
        break;
    case kSubLiftRideMsg:
        if (h.window_busy(h.user) == 0u) {
            ops.wrap_lift_scroll(h.user);
            h.start_message(h.user, kMsgLiftStart);
            h.set_game_request(h.user, kRequestMessage);
            ops.set_lift_actor_mode(h.user, ops.actor_slot(h.user), 2u);
            h.cursor->sub_step = kSubLiftRideScroll;
        }
        break;
    case kSubLiftRideScroll:
        ops.wrap_lift_scroll(h.user);
        break;
    case kSubLiftRideCam:
        if (h.game_request(h.user) != kRequestMessage &&
            ops.spawn_lift_camera(h.user, kLiftCamRideX, kLiftCamRideZ, kLiftCamRideLayer) != 0u) {
            h.cursor->timer = kLiftRideWaitTicks;
            h.cursor->sub_step = kSubLiftRideFadeOut;
            ops.halve_camera_speed(h.user);
        }
        ops.wrap_lift_scroll(h.user);
        break;
    case kSubLiftRideFadeOut:
        h.cursor->timer = static_cast<u16>(h.cursor->timer - 1u);
        if (h.cursor->timer == 0u) {
            h.set_ui_mode(h.user, kUiFadeOut);
            h.cursor->sub_step = kSubLiftEndMsg;
        }
        ops.wrap_lift_scroll(h.user);
        break;
    default:
        break;
    }
}

void StepCaerXhanLiftEnd(Host& h, const LiftOps& ops) noexcept {
    switch (h.cursor->sub_step) {
    case kSubLiftEndMsg:
        if (h.window_busy(h.user) == 0u) {
            h.set_area_draw_flags(h.user, 0u);
            WaitMessage(h, kMsgLiftEnd, kSubLiftEndWaitMsg);
        }
        break;
    case kSubLiftEndWaitMsg:
        if (h.game_request(h.user) != kRequestMessage) {
            h.cursor->sub_step = kSubLiftEndWarp;
        }
        break;
    case kSubLiftEndWarp:
        h.vars->bytes[kVarSlot3] = kVar3WarpCue;
        h.area_change(h.user, static_cast<i32>(kAreaMyriaStationWorkers), TileCoord(kStationTileX),
                      TileCoord(kStationTileY), kStationEntryFlags);
        h.set_entry_mode(h.user, kSlotNone);
        h.set_request_type(h.user, kSlotNone);
        h.set_prev_selection(h.user, kSlotNone);
        h.cursor->sub_step = kSubLiftEndFadeIn;
        break;
    case kSubLiftEndFadeIn:
        if (h.window_busy(h.user) == 0u) {
            h.set_ui_mode(h.user, kUiFadeIn);
            h.set_area_draw_flags(h.user, kAreaDrawAll);
            ops.bgm_request(h.user, kBgmStationArrival);
            h.cursor->sub_step = kSubLiftEndFinish;
        }
        break;
    case kSubLiftEndFinish:
        if (h.vars->bytes[kVarSlot3] == kVar3FinishCue && ops.emi_ready(h.user) != 0u) {
            h.vars->bytes[kVarSlot3] = static_cast<u8>(h.vars->bytes[kVarSlot3] + 1u);
            h.set_flag(h.user, kFlagLiftDone);
            ReturnToStart(h);
        }
        break;
    default:
        break;
    }
}

void StepCaerXhanLiftSetup(Host& h, const LiftOps& ops) noexcept {
    switch (h.cursor->sub_step) {
    case 0u:
        h.vars->bytes[0] = 0u;
        h.set_flag(h.user, kFlagLiftSetup);
        h.area_change(h.user, static_cast<i32>(kAreaCaerXhanLiftArea), TileCoord(kLiftSetupTileX),
                      TileHalfCoord(kLiftSetupHalfY), kAreaEntryLoad | kFacingUpRight);
        h.cursor->sub_step = 1u;
        break;
    case 1u:
        if (h.vars->bytes[0] == 1u &&
            ops.spawn_lift_camera(h.user, kLiftCamSetupX, kLiftCamSetupZ, kLiftCamSetupLayer) != 0u) {
            h.cursor->sub_step = 2u;
        }
        break;
    case 2u:
        if (h.vars->bytes[0] == 2u &&
            ops.spawn_lift_camera(h.user, kLiftCamSecondX, static_cast<i16>(kAngle45), kLiftCamSetupLayer) != 0u) {
            ReturnToStart(h);
        }
        break;
    default:
        break;
    }
}

void StepCaerXhanLift(Host& h, const LiftOps& ops) noexcept {
    if (h.cursor->sub_step <= 2u) {
        StepCaerXhanLiftSetup(h, ops);
        return;
    }
    switch (h.cursor->sub_step) {
    case kSubLiftSetupParty:
        h.setup_party(h.user, kLiftPartyPreset);
        h.cursor->sub_step = kSubLiftWaitFadeCue;
        break;
    case kSubLiftWaitFadeCue:
        if (h.vars->bytes[kVarSlot3] == kVar3FadeCue) {
            h.set_ui_mode(h.user, kUiFadeOut);
            h.cursor->sub_step = kSubLiftPromptMsg;
        }
        break;
    case kSubLiftPromptMsg:
        if (h.window_busy(h.user) == 0u) {
            h.set_area_draw_flags(h.user, 0u);
            WaitMessage(h, kMsgLiftPrompt, kSubLiftWaitPrompt);
        }
        break;
    case kSubLiftWaitPrompt:
        if (h.game_request(h.user) != kRequestMessage) {
            h.cursor->sub_step = kSubLiftBoard;
        }
        break;
    case kSubLiftBoard:
        ops.set_scene_event_flag(h.user, kEventLiftBoarded);
        h.area_change(h.user, static_cast<i32>(kAreaCaerXhanLiftRide), TileCoord(kLiftBoardTileX),
                      TileCoord(kLiftBoardTileY), kAreaEntryLoad | kFacingUpLeft);
        h.set_entry_mode(h.user, kSlotNone);
        h.set_request_type(h.user, kSlotNone);
        h.set_prev_selection(h.user, kPrevLiftBoard);
        h.cursor->sub_step = kSubLiftRideFadeIn;
        break;
    default:
        if (h.cursor->sub_step <= kSubLiftRideFadeOut) {
            StepCaerXhanLiftRide(h, ops);
        } else {
            StepCaerXhanLiftEnd(h, ops);
        }
        break;
    }
}

} // namespace bof3::story::desert_lift

namespace bof3::story::desert_lift {

void StepOasisLate(Host& h, const OasisOps& ops) noexcept {
    switch (h.cursor->sub_step) {
    case kSubOasisFadeOut:
        if (h.vars->bytes[0] == kVarOasisFadeCue) {
            h.set_ui_mode(h.user, kUiFadeOut);
            h.cursor->sub_step = kSubOasisShowMsg;
        }
        break;
    case kSubOasisShowMsg:
        if (h.window_busy(h.user) == 0u) {
            h.set_area_draw_flags(h.user, 0u);
            WaitMessage(h, kMsgOasis, kSubOasisClearFatigue);
        }
        break;
    case kSubOasisClearFatigue:
        if (h.game_request(h.user) != kRequestMessage) {
            ops.clear_nina_fatigue(h.user);
            h.rebuild_party(h.user);
            ops.thread_wait_one(h.user);
            h.set_game_request(h.user, kRequestOasisRest);
            h.cursor->sub_step = kSubOasisWarpRest;
        }
        break;
    case kSubOasisWarpRest:
        if (h.game_request(h.user) == kRequestIdle) {
            h.set_script(h.user);
            h.vars->bytes[0] = 0u;
            h.set_flag(h.user, kFlagOasisRestDone);
            h.area_change(h.user, static_cast<i32>(kAreaOasis), TileCoord(kOasisRestTileX), TileCoord(kOasisRestTileY),
                          kFacingUp);
            h.set_request_type(h.user, kSlotNone);
            h.set_entry_mode(h.user, kSlotNone);
            h.cursor->sub_step = kSubOasisFadeIn;
        }
        break;
    case kSubOasisFadeIn:
        if (h.game_request(h.user) == kRequestIdle) {
            h.set_area_draw_flags(h.user, kAreaDrawAll);
            h.set_ui_mode(h.user, kUiFadeIn);
            h.cursor->sub_step = kSubOasisFinish;
        }
        break;
    case kSubOasisFinish:
        if (h.window_busy(h.user) == 0u) {
            h.set_game_flags(h.user, static_cast<u16>(h.game_flags(h.user) & static_cast<u16>(~kFlagScrollLock)));
            h.clear_script(h.user);
            ReturnToStart(h);
        }
        break;
    default:
        break;
    }
}

void StepOasis(Host& h, const OasisOps& ops) noexcept {
    switch (h.cursor->sub_step) {
    case 0u:
        if (h.vars->bytes[0] == 2u) {
            h.area_change(h.user, static_cast<i32>(kAreaOasis), TileHalfCoord(kOasisEntryHalfX),
                          TileHalfCoord(kOasisEntryHalfY), kAreaEntryLoad | kFacingUp);
            h.cursor->sub_step = 1u;
        }
        break;
    case 1u:
        if (h.vars->bytes[0] == kVarOasisIntroDone) {
            h.set_flag(h.user, kFlagOasisIntro);
            h.area_change(h.user, static_cast<i32>(kAreaOasis), TileHalfCoord(kOasisIntroHalfX),
                          TileCoord(kOasisIntroTileY), kFacingRight);
            h.set_request_type(h.user, kSlotNone);
            h.set_entry_mode(h.user, kUiSlowFadeOut);
            h.cursor->sub_step = 2u;
        }
        break;
    case 2u:
        if (h.window_busy(h.user) == 0u) {
            h.cursor->sub_step = kSubOasisWaitTimer;
        }
        break;
    case kSubOasisWaitTimer:
        h.cursor->timer = static_cast<u16>(h.cursor->timer - 1u);
        if (h.cursor->timer == 0u) {
            h.set_ui_mode(h.user, kUiFadeIn);
            h.set_area_draw_flags(h.user, kAreaDrawAll);
            h.cursor->sub_step = kSubOasisWalkNorth;
            h.vars->bytes[0] = static_cast<u8>(h.vars->bytes[0] + 1u);
        }
        break;
    case kSubOasisWalkNorth:
        if (h.vars->bytes[0] == kVarOasisNorthCue) {
            h.area_change(h.user, static_cast<i32>(kAreaOasis), TileHalfCoord(kOasisNorthHalfX),
                          TileCoord(kOasisNorthTileY), kAreaEntryLoad | kFacingRight);
            h.cursor->sub_step = kSubOasisSecondBeat;
        }
        break;
    case kSubOasisSecondBeat:
        if (h.vars->bytes[0] == kVarOasisSecondCue) {
            h.set_flag(h.user, kFlagOasisSecond);
            h.area_change(h.user, static_cast<i32>(kAreaOasis), TileCoord(kOasisSecondTileX),
                          TileCoord(kOasisSecondTileY), kAreaEntryLoad | kFacingDownRight);
            h.cursor->sub_step = kSubOasisReturnCamp;
        }
        break;
    case kSubOasisReturnCamp:
        if (h.vars->bytes[0] == kVarOasisCampCue) {
            h.area_change(h.user, static_cast<i32>(kAreaOasis), TileCoord(kOasisCampTileX),
                          TileHalfCoord(kOasisCampHalfY), kAreaEntryLoad | kFacingDown);
            h.cursor->sub_step = kSubOasisFadeOut;
        }
        break;
    default:
        StepOasisLate(h, ops);
        break;
    }
}

} // namespace bof3::story::desert_lift

namespace bof3::story::dragnier_surface {

void StepDragnierEarlyCut(Host& h, const DragnierOps& ops) noexcept {
    switch (h.cursor->sub_step) {
    case kSubWarpPlaza:
        if (h.vars->bytes[0] == kVarPlazaCue) {
            h.set_flag(h.user, kFlagStage11);
            h.set_flag(h.user, kFlagLayer21);
            h.area_change(h.user, static_cast<i32>(kAreaDragnierSurface), kPlazaX, kPlazaY,
                          kAreaEntryLoad | kFacingDownRight);
            h.set_request_type(h.user, kSlotNone);
            h.set_prev_selection(h.user, kSlotNone);
            h.cursor->sub_step = kSubWaitPlazaFade;
        }
        break;
    case kSubWaitPlazaFade:
        if (h.window_busy(h.user) == 0u) {
            h.clear_flag(h.user, kFlagLayer20);
            h.cursor->timer = kFadeWaitTicks;
            h.cursor->sub_step = kSubDelayCut;
        }
        break;
    case kSubDelayCut:
        h.cursor->timer = static_cast<u16>(h.cursor->timer - 1u);
        if (h.cursor->timer == 0u) {
            h.set_ui_mode(h.user, kUiFadeIn);
            h.set_area_draw_flags(h.user, kAreaDrawAll);
            ops.set_cam_tilt(h.user, kCutCamAngleX, kCutCamOffsetZ);
            const u8 slot = h.find_free_spawned(h.user);
            ops.set_actor_slot(h.user, slot);
            if (slot != kSlotNone) {
                ops.spawn_cut_actor(h.user, slot);
            }
            h.cursor->sub_step = kSubWaitCutActor;
        }
        break;
    default:
        break;
    }
}

void StepDragnierEarly(Host& h, const DragnierOps& ops) noexcept {
    if (h.cursor->sub_step >= kSubWarpPlaza) {
        StepDragnierEarlyCut(h, ops);
        return;
    }
    switch (h.cursor->sub_step) {
    case kSubSetup:
        h.area_change(h.user, static_cast<i32>(kAreaDragnierSurface), kStartX, kStartY,
                      kAreaEntryLoad | kFacingUpRight);
        h.cursor->sub_step = kSubWaitCamCue;
        break;
    case kSubWaitCamCue:
        if (h.vars->bytes[0] == kVarCamCue) {
            const u8 slot = h.find_free_spawned(h.user);
            ops.set_actor_slot(h.user, slot);
            if (slot != kSlotNone) {
                ops.spawn_cam_current(h.user, slot, kAngle45, kCamLayer20);
                h.cursor->sub_step = kSubWaitCamActor;
            }
        }
        break;
    case kSubWaitCamActor:
        if ((ops.spawned_flags(h.user, ops.actor_slot(h.user)) & kActorInUse) == 0u) {
            h.cursor->sub_step = kSubWarpOverlook;
            h.vars->bytes[0] = static_cast<u8>(h.vars->bytes[0] + 1u);
        }
        break;
    case kSubWarpOverlook:
        if (h.vars->bytes[0] == kVarOverlookCue) {
            h.set_flag(h.user, kFlagLayer20);
            h.area_change(h.user, static_cast<i32>(kAreaDragnierSurface), kOverlookX, kOverlookY, kOverlookEntry);
            h.cursor->sub_step = kSubWarpPlaza;
        }
        break;
    default:
        break;
    }
}

void StepDragnierMidFade(Host& h) noexcept {
    switch (h.cursor->sub_step) {
    case kSubAfterMsgA:
        if (h.game_request(h.user) != kRequestMessage) {
            h.set_flag(h.user, kFlagLayer22);
            h.clear_flag(h.user, kFlagLayer21);
            h.area_change(h.user, static_cast<i32>(kAreaDragnierSurface), kMidEndX, kMidEndY,
                          kAreaEntryLoad | kFacingDown);
            h.set_entry_mode(h.user, kSlotNone);
            h.set_request_type(h.user, kSlotNone);
            h.cursor->sub_step = kSubFadeInMid;
        }
        break;
    case kSubFadeInMid:
        if (h.window_busy(h.user) == 0u) {
            h.set_ui_mode(h.user, kUiFadeIn);
            h.set_area_draw_flags(h.user, kAreaDrawAll);
            h.cursor->sub_step = kSubWaitMidFade;
        }
        break;
    case kSubWaitMidFade:
        if (h.window_busy(h.user) == 0u) {
            h.cursor->sub_step = kSubFinishMid;
            h.vars->bytes[0] = static_cast<u8>(h.vars->bytes[0] + 1u);
        }
        break;
    case kSubFinishMid:
        if (h.vars->bytes[0] == 0u) {
            h.clear_script(h.user);
            h.set_flag(h.user, kFlagStage12);
            ReturnToStart(h);
            h.set_game_flags(h.user, static_cast<u16>(h.game_flags(h.user) | kGameFlagSceneLock));
        }
        break;
    default:
        break;
    }
}

void StepDragnierMid(Host& h, const DragnierOps& ops) noexcept {
    if (h.cursor->sub_step >= kSubAfterMsgA) {
        StepDragnierMidFade(h);
        return;
    }
    switch (h.cursor->sub_step) {
    case kSubWaitCutActor:
        if ((ops.spawned_flags(h.user, ops.actor_slot(h.user)) & kActorInUse) == 0u) {
            h.cursor->sub_step = kSubSpawnNpc;
            h.vars->bytes[0] = static_cast<u8>(h.vars->bytes[0] + 1u);
        }
        break;
    case kSubSpawnNpc:
        if (h.vars->bytes[0] == kVarSpawnNpcCue) {
            const u8 slot = h.find_free_spawned(h.user);
            ops.set_actor_slot(h.user, slot);
            if (slot != kSlotNone) {
                ops.spawn_typed_actor(h.user, slot, kActorTypeElderGuide);
            }
            h.cursor->sub_step = kSubFadeToMsg;
        }
        break;
    case kSubFadeToMsg:
        if (h.vars->bytes[0] == kVarFadeOutCue) {
            h.set_ui_mode(h.user, kUiFadeOut);
            h.cursor->sub_step = kSubWaitBlackout;
        }
        break;
    case kSubWaitBlackout:
        if (h.window_busy(h.user) == 0u) {
            h.cursor->timer = kFadeWaitTicks;
            h.set_area_draw_flags(h.user, 0u);
            h.cursor->sub_step = kSubDelayMsgA;
        }
        break;
    case kSubDelayMsgA:
        h.cursor->timer = static_cast<u16>(h.cursor->timer - 1u);
        if (h.cursor->timer == 0u) {
            h.play_se(h.user, AreaSe(kSeMsgReveal));
            WaitMessage(h, kMsgDragnierA, kSubAfterMsgA);
        }
        break;
    default:
        break;
    }
}

void StepDragnierLateEnd(Host& h) noexcept {
    switch (h.cursor->sub_step) {
    case kSubWaitMsgC:
        if (h.window_busy(h.user) == 0u) {
            h.set_area_draw_flags(h.user, kAreaDrawAll);
            WaitMessage(h, kMsgDragnierC, kSubAfterMsgC);
        }
        break;
    case kSubAfterMsgC:
        if (h.game_request(h.user) != kRequestMessage) {
            h.set_flag(h.user, kFlagStage15);
            h.area_change(h.user, static_cast<i32>(kAreaDragnierSurface), kFinalWarpX, kFinalWarpY, kFinalWarpEntry);
            h.cursor->sub_step = kSubWaitFinalCue;
        }
        break;
    case kSubWaitFinalCue:
        if (h.vars->bytes[0] == kVarLateFinishCue) {
            h.cursor->sub_step = kSubFinishLate;
        }
        break;
    case kSubFinishLate:
        if (h.vars->bytes[0] == 0u) {
            h.clear_script(h.user);
            h.set_game_flags(h.user, static_cast<u16>(h.game_flags(h.user) & static_cast<u16>(~kGameFlagSceneLock)));
            h.set_flag(h.user, kFlagStage16);
            ReturnToStart(h);
        }
        break;
    default:
        break;
    }
}

void StepDragnierLate(Host& h, const DragnierOps& ops) noexcept {
    if (h.cursor->sub_step >= kSubWaitMsgC) {
        StepDragnierLateEnd(h);
        return;
    }
    switch (h.cursor->sub_step) {
    case kSubMsgB:
        WaitMessage(h, kMsgDragnierB, kSubWaitMsgB);
        break;
    case kSubWaitMsgB:
        if (h.game_request(h.user) != kRequestMessage) {
            h.clear_script(h.user);
            ReturnToStart(h);
        }
        break;
    case kSubAfterMsgCTrigger:
        if (h.game_request(h.user) != kRequestMessage) {
            h.run_scenario(h.user, kLateScenarioId);
            h.setup_party(h.user, kLateScenarioId);
            ops.snap_member2_from_script_actor(h.user);
            h.cursor->sub_step = kSubWarpEnding;
        }
        break;
    case kSubWarpEnding:
        if (h.vars->bytes[0] == 2u) {
            h.set_flag(h.user, kFlagStage14);
            h.clear_flag(h.user, kFlagLayer22);
            h.area_change(h.user, static_cast<i32>(kAreaDragnierSurface), kLateWarpX, kLateWarpY, kLateWarpEntry);
            h.set_entry_mode(h.user, kSlotNone);
            h.set_request_type(h.user, kSlotNone);
            h.set_area_draw_flags(h.user, 0u);
            h.cursor->sub_step = kSubWaitMsgC;
        }
        break;
    default:
        break;
    }
}

void StepDragnierSurface(Host& h, const DragnierOps& ops) noexcept {
    if (h.cursor->sub_step <= kSubDelayCut) {
        StepDragnierEarly(h, ops);
    } else if (h.cursor->sub_step <= kSubFinishMid) {
        StepDragnierMid(h, ops);
    } else {
        StepDragnierLate(h, ops);
    }
}

} // namespace bof3::story::dragnier_surface

namespace bof3::story::fairy_dolphin {

void StepFairyDolphin(Host& h) noexcept {
    switch (h.cursor->sub_step) {
    case 0u:
        if (h.vars->bytes[0] == kVarDolphinStart) {
            h.cursor->sub_step = 1u;
        }
        break;
    case 1u:
        if (h.vars->bytes[0] == kVarDolphinMid) {
            h.cursor->sub_step = 2u;
        }
        break;
    case 2u:
        if (h.vars->bytes[0] == kVarDolphinFade) {
            h.set_ui_mode(h.user, kUiFadeOut);
            h.cursor->sub_step = kSubDolphinWaitFade;
        }
        break;
    case kSubDolphinWaitFade:
        if (h.window_busy(h.user) == 0u) {
            h.vars->bytes[0] = static_cast<u8>(h.vars->bytes[0] + 1u);
            h.rebuild_party(h.user);
            h.bgm_pause(h.user, h.bgm_id(h.user));
            h.xa_start(h.user, 0, 1);
            h.set_area_draw_flags(h.user, 0u);
            h.cursor->sub_step = kSubDolphinWaitXa;
        }
        break;
    case kSubDolphinWaitXa:
        if (h.xa_idle(h.user) != 0u) {
            h.bgm_resume(h.user, h.bgm_id(h.user));
            h.cursor->flags = static_cast<u8>(h.cursor->flags & kCursorFlagClearMask);
            h.set_flag(h.user, 2u);
            h.area_change(h.user, static_cast<i32>(kAreaFairyVillageDolphin),
                          TileCoord(kDolphinReturnTileX) + kCoordHalf, TileCoord(kDolphinReturnTileY),
                          kAreaEntryLoad | kFacingRight);
            h.set_request_type(h.user, kSlotNone);
            h.set_entry_mode(h.user, kSlotNone);
            h.cursor->sub_step = kSubDolphinFadeIn;
        }
        break;
    case kSubDolphinFadeIn:
        if (h.window_busy(h.user) == 0u) {
            h.set_area_draw_flags(h.user, kAreaDrawAll);
            h.set_ui_mode(h.user, kUiFadeIn);
            h.cursor->sub_step = kSubDolphinFinish;
        }
        break;
    case kSubDolphinFinish:
        if (h.window_busy(h.user) == 0u) {
            h.vars->bytes[0] = static_cast<u8>(h.vars->bytes[0] + 1u);
            h.clear_script(h.user);
            h.set_game_flags(h.user, static_cast<u16>(h.game_flags(h.user) & static_cast<u16>(~kFlagScrollLock)));
            ReturnToStart(h);
        }
        break;
    default:
        break;
    }
}

} // namespace bof3::story::fairy_dolphin

namespace bof3::story::gisshan_camp {

void StepGisshanBattleLate(Host& h, const GisshanOps& ops) noexcept {
    switch (h.cursor->sub_step) {
    case kSubGisshanCue12:
        if (h.vars->bytes[0] == kVarGisshanCue12) {
            h.cursor->sub_step = kSubGisshanCue13;
        }
        break;
    case kSubGisshanCue13:
        if (h.vars->bytes[0] == kVarGisshanCue13) {
            h.cursor->timer = 0u;
            h.cursor->sub_step = kSubGisshanRocks;
        }
        break;
    case kSubGisshanRocks:
        if (h.vars->bytes[0] == kVarGisshanCue14) {
            const u8 slot = h.find_free_spawned(h.user);
            if (slot != kSlotNone) {
                ops.spawn_camera_current_z(h.user, slot, kCamAngleRocks, kCamLayerRocks);
                h.cursor->sub_step = kSubGisshanBgm;
            }
        }
        ops.spawn_volcano_rocks(h.user, h.cursor->timer);
        h.cursor->timer = static_cast<u16>(h.cursor->timer + 1u);
        break;
    case kSubGisshanBgm:
        if (h.vars->bytes[0] == kVarGisshanCue15) {
            h.bgm_play(h.user, kBgmGisshan, static_cast<i32>(kBgmCueLevel), static_cast<i32>(kBgmCueShape));
            h.cursor->timer = 0u;
            h.cursor->sub_step = kSubGisshanStart;
            break;
        }
        ops.spawn_volcano_rocks(h.user, h.cursor->timer);
        h.cursor->timer = static_cast<u16>(h.cursor->timer + 1u);
        break;
    case kSubGisshanStart:
        if (h.vars->bytes[0] == kVarGisshanCue18) {
            h.battle_scripted(h.user, static_cast<i32>(kBattleGisshan));
            h.cursor->sub_step = kSubGisshanBattle;
        }
        break;
    case kSubGisshanFinish:
        h.set_flag(h.user, kFlagGisshanCleared);
        h.clear_script(h.user);
        h.vars->bytes[0] = 0u;
        ReturnToStart(h);
        break;
    default:
        break;
    }
}

void StepGisshanBattle(Host& h, const GisshanOps& ops) noexcept {
    switch (h.cursor->sub_step) {
    case 0u: {
        const u8 slot = h.find_free_spawned(h.user);
        ops.set_member0_param(h.user, slot);
        if (slot != kSlotNone) {
            ops.spawn_lead_indicator(h.user, slot);
            h.cursor->sub_step = 1u;
        }
        break;
    }
    case 1u:
        if ((ops.spawned_flags(h.user, ops.member0_param(h.user)) & kActorInUse) == 0u) {
            h.vars->bytes[0] = 1u;
            h.start_scroll(h.user, 0);
            h.cursor->sub_step = 2u;
        }
        break;
    case 2u:
        if (h.vars->bytes[0] == 2u) {
            h.battle_encounter(h.user, TileCoord(kGisshanTileX), TileCoord(kGisshanTileY), kEncounterGisshan);
            h.setup_party(h.user, 0);
            h.cursor->sub_step = kSubGisshanFade;
        }
        break;
    case kSubGisshanFade:
        if (h.vars->bytes[0] == kVarGisshanCue9) {
            h.bgm_fade_out(h.user, h.bgm_id(h.user), static_cast<i32>(kBgmCueLevel), static_cast<i32>(kBgmCueShape));
            h.cursor->sub_step = kSubGisshanPillar;
        }
        break;
    case kSubGisshanPillar:
        if (h.vars->bytes[0] == kVarGisshanCue10) {
            const u8 slot = h.find_free_spawned(h.user);
            if (slot != kSlotNone) {
                ops.spawn_volcano_pillar(h.user, slot);
                h.cursor->timer = kVolcanoPillarWaitTicks;
                h.cursor->sub_step = kSubGisshanCam;
            }
        }
        break;
    case kSubGisshanCam:
        if (h.cursor->timer == 0u) {
            const u8 slot = h.find_free_spawned(h.user);
            if (slot != kSlotNone) {
                ops.spawn_camera_current_z(h.user, slot, kCamAnglePillar, kCamLayerPillar);
                h.vars->bytes[0] = static_cast<u8>(h.vars->bytes[0] + 1u);
                h.play_se(h.user, AreaSe(kSeVolcanoBurst));
                h.cursor->sub_step = kSubGisshanCue12;
            }
        } else {
            h.cursor->timer = static_cast<u16>(h.cursor->timer - 1u);
        }
        break;
    default:
        StepGisshanBattleLate(h, ops);
        break;
    }
}

void StepUrkanCamp(Host& h) noexcept {
    switch (h.cursor->sub_step) {
    case 0u:
        h.area_change(h.user, static_cast<i32>(kAreaCampBeforeAngelTower), kCampEntryX, kCampEntryY, kFacingUp);
        h.set_prev_selection(h.user, kPrevUrkanCamp);
        h.cursor->sub_step = 1u;
        break;
    case 1u:
        if (h.window_busy(h.user) == 0u) {
            h.cursor->sub_step = 2u;
        }
        break;
    case 2u:
        if (h.vars->bytes[0] == kVarGisshanCue9) {
            h.set_flag(h.user, kFlagUrkanCampDone);
            h.area_change(h.user, static_cast<i32>(kAreaUrkanTapaWorldMap), kUrkanMapX, kUrkanMapY, kFacingRight);
            h.set_game_flags(h.user, static_cast<u16>(h.game_flags(h.user) & static_cast<u16>(~kFlagScrollLock)));
            h.clear_script(h.user);
            ReturnToStart(h);
        }
        break;
    default:
        break;
    }
}

} // namespace bof3::story::gisshan_camp

namespace bof3::story::mine_dragon {

void StepMineDragonEarly(Host& h, const MineDragonOps& ops) noexcept {
    switch (h.cursor->sub_step) {
    case 0u:
        h.vars->ClearAll();
        h.setup_party(h.user, kDragonPresetStart);
        ops.prepare_camera_scroll(h.user);
        h.cursor->sub_step = 1u;
        break;
    case 1u:
        if (ops.camera_moving(h.user) == 0u) {
            ops.snap_party_and_advance(h.user);
            h.vars->bytes[0] = 1u;
            h.cursor->sub_step = 2u;
        }
        break;
    case 2u:
        if (h.vars->bytes[0] == kVarDragonCue5) {
            const u8 slot = h.find_free_spawned(h.user);
            if (slot != kSlotNone) {
                ops.spawn_dragon_actor(h.user, slot);
            }
            h.cursor->sub_step = kSubDragonSpawn;
        }
        break;
    case kSubDragonSpawn:
        if (h.vars->bytes[0] == kVarDragonCue6) {
            h.cursor->timer = kDragonWaitTicksShort;
            h.cursor->sub_step = kSubDragonFadeWait;
            ops.decrescendo_current_bgm(h.user, static_cast<i32>(kBgmCueLevel), kDragonFadeTicks);
        }
        break;
    case kSubDragonFadeWait: {
        const u16 prev = h.cursor->timer;
        h.cursor->timer = static_cast<u16>(prev - 1u);
        if (prev == 0u) {
            h.vars->bytes[0] = static_cast<u8>(h.vars->bytes[0] + 1u);
            h.battle_encounter(h.user, kDragonEncounterX, kDragonEncounterY, kEncounterDragon);
            ops.stop_current_bgm(h.user);
            h.cursor->sub_step = kSubDragonCue0B;
        }
        break;
    }
    case kSubDragonCue0B:
        if (h.vars->bytes[0] == kVarDragonCue0B) {
            h.cursor->timer = kDragonWaitTicksLong;
            h.cursor->sub_step = kSubDragonWait97;
        }
        break;
    case kSubDragonWait97: {
        const u16 prev = h.cursor->timer;
        h.cursor->timer = static_cast<u16>(prev - 1u);
        if (prev == 0u) {
            h.cursor->timer = kDragonWaitTicksShort;
            h.vars->bytes[0] = static_cast<u8>(h.vars->bytes[0] + 1u);
            h.cursor->sub_step = kSubDragonWait32;
        }
        break;
    }
    default:
        break;
    }
}

void StepMineDragonMid(Host& h) noexcept {
    switch (h.cursor->sub_step) {
    case kSubDragonWait32: {
        const u16 prev = h.cursor->timer;
        h.cursor->timer = static_cast<u16>(prev - 1u);
        if (prev == 0u) {
            h.cursor->sub_step = kSubDragonRoarSe;
        }
        break;
    }
    case kSubDragonRoarSe:
        h.play_se(h.user, AreaSe(kSeDragonRoarA));
        h.cursor->sub_step = kSubDragonWaitWindow;
        break;
    case kSubDragonWaitWindow:
        if (h.window_busy(h.user) == 0u) {
            h.vars->bytes[0] = static_cast<u8>(h.vars->bytes[0] + 1u);
            h.cursor->sub_step = kSubDragonMsg;
        }
        break;
    case kSubDragonMsg:
        if (h.vars->bytes[0] == kVarDragonCue17) {
            h.set_area_draw_flags(h.user, 0u);
            h.bgm_pause(h.user, kBgmDragonPause);
            WaitMessage(h, kMsgMineDragon, kSubDragonMsgDone);
        }
        break;
    case kSubDragonMsgDone:
        if (h.game_request(h.user) != kRequestMessage) {
            h.set_area_draw_flags(h.user, kAreaDrawAll);
            h.bgm_resume(h.user, kBgmDragonPause);
            h.play_se(h.user, AreaSe(kSeDragonRoarB));
            h.vars->bytes[0] = static_cast<u8>(h.vars->bytes[0] + 1u);
            h.cursor->sub_step = kSubDragonBattle;
        }
        break;
    case kSubDragonBattle:
        if (h.vars->bytes[0] == kVarDragonCue19) {
            h.battle_scripted(h.user, static_cast<i32>(kBattleDragonZombie));
            h.cursor->sub_step = kSubDragonPostLoad - 1u;
        }
        break;
    default:
        break;
    }
}

void StepMineDragonLate(Host& h, const MineDragonOps& ops) noexcept {
    switch (h.cursor->sub_step) {
    case kSubDragonPostLoad:
        ops.load_archive_blocking(h.user, kArchiveA108Se2);
        h.setup_party(h.user, kDragonPresetEnd);
        h.vars->bytes[0] = static_cast<u8>(h.vars->bytes[0] + 1u);
        h.cursor->sub_step = kSubDragonSpawnEnd;
        break;
    case kSubDragonSpawnEnd:
        if (h.vars->bytes[0] == kVarDragonCue23) {
            const u8 slot = h.find_free_spawned(h.user);
            if (slot != kSlotNone) {
                ops.spawn_dragon_end_actor(h.user, slot);
            }
            h.cursor->timer = kDragonEndWaitTicks;
            h.cursor->sub_step = kSubDragonEndBgm;
        }
        break;
    case kSubDragonEndBgm: {
        const u16 prev = h.cursor->timer;
        h.cursor->timer = static_cast<u16>(prev - 1u);
        if (prev == 0u) {
            h.bgm_play(h.user, kBgmDragonEnd, static_cast<i32>(kBgmCueLevel), kBgmDragonEndShape);
            h.cursor->timer = kDragonEndDelayTicks;
            h.vars->bytes[0] = static_cast<u8>(h.vars->bytes[0] + 1u);
            h.cursor->sub_step = kSubDragonEndDelay;
        }
        break;
    }
    case kSubDragonEndDelay: {
        const u16 prev = h.cursor->timer;
        h.cursor->timer = static_cast<u16>(prev - 1u);
        if (prev == 0u) {
            h.cursor->sub_step = kSubDragonFinish;
        }
        break;
    }
    case kSubDragonFinish:
        if (h.vars->bytes[0] == 0u) {
            ops.set_found_gene_flag(h.user, kGeneDragonBitA);
            ops.set_found_gene_flag(h.user, kGeneDragonBitB);
            h.set_flag(h.user, kFlagMineDragonDone);
            h.set_game_flags(h.user, static_cast<u16>(h.game_flags(h.user) & static_cast<u16>(~kFlagScrollLock)));
            h.clear_script(h.user);
            ReturnToStart(h);
        }
        break;
    default:
        break;
    }
}

void StepMineDragon(Host& h, const MineDragonOps& ops) noexcept {
    if (h.cursor->sub_step <= kSubDragonWait97) {
        StepMineDragonEarly(h, ops);
    } else if (h.cursor->sub_step <= kSubDragonBattle) {
        StepMineDragonMid(h);
    } else {
        StepMineDragonLate(h, ops);
    }
}

} // namespace bof3::story::mine_dragon

namespace bof3::story::momo_tower {

void StepFactoryPrompts(Host& h) noexcept {
    switch (h.cursor->sub_step) {
    case kSubFactoryPromptA:
        WaitMessage(h, kMsgFactoryA, kSubFactoryPromptAWait);
        break;
    case kSubFactoryPromptAWait:
        if (h.game_request(h.user) == kRequestMessage) {
            break;
        }
        if (h.vars->bytes[0] != kVarFactoryCue0A) {
            h.clear_script(h.user);
            ReturnToStart(h);
            break;
        }
        h.setup_party(h.user, kFactoryPresetPrompt);
        h.cursor->sub_step = kSubFactoryPromptADone;
        break;
    case kSubFactoryPromptADone:
        if (h.vars->bytes[0] == kVarFactoryCue19) {
            h.set_flag(h.user, kFlagFactoryPromptDone);
            h.clear_script(h.user);
            ReturnToStart(h);
        }
        break;
    case kSubFactoryPromptB:
        WaitMessage(h, kMsgFactoryB, kSubFactoryPromptBWait);
        break;
    case kSubFactoryPromptBWait:
        if (h.game_request(h.user) != kRequestMessage) {
            h.clear_script(h.user);
            ReturnToStart(h);
        }
        break;
    default:
        break;
    }
}

void StepFactoryBossExit(Host& h) noexcept {
    switch (h.cursor->sub_step) {
    case kSubFactoryWarp:
        if (h.window_busy(h.user) == 0u) {
            h.set_area_draw_flags(h.user, 0u);
            h.cursor->sub_step = kSubFactoryFadeIn;
            h.set_flag(h.user, kFlagFactoryCleared);
            h.area_change(h.user, static_cast<i32>(kAreaHiddenFactoryHugeSlug), kFactoryWarpX, kFactoryWarpY,
                          kAreaEntryLoad | kFacingLeft);
            h.set_prev_selection(h.user, kPrevFactoryWarp);
        }
        break;
    case kSubFactoryFadeIn:
        if (h.vars->bytes[0] == 1u) {
            h.set_ui_mode(h.user, kUiSlowFadeIn);
            h.set_area_draw_flags(h.user, kAreaDrawAll);
            h.play_se(h.user, AreaSe(kSeFactoryFadeIn));
            h.cursor->sub_step = kSubFactoryWaitFade;
        }
        break;
    case kSubFactoryWaitFade:
        if (h.window_busy(h.user) == 0u) {
            h.vars->bytes[0] = 2u;
            h.cursor->sub_step = kSubFactoryFinish;
        }
        break;
    case kSubFactoryFinish:
        if (h.vars->bytes[0] == kVarFactoryCue0E) {
            h.set_game_flags(h.user, static_cast<u16>(h.game_flags(h.user) ^ kFlagScrollLock));
            h.clear_script(h.user);
            ReturnToStart(h);
        }
        break;
    default:
        StepFactoryPrompts(h);
        break;
    }
}

void StepFactoryBoss(Host& h, const FactoryOps& ops) noexcept {
    switch (h.cursor->sub_step) {
    case 0u:
        if (ops.member2_field_mode(h.user) != kFactorySkipFieldMode) {
            h.set_game_flags(h.user, static_cast<u16>(h.game_flags(h.user) | kFlagScrollLock));
            h.setup_party(h.user, kFactoryPresetStart);
            h.start_scroll(h.user, 1);
            h.cursor->sub_step = 1u;
        }
        break;
    case 1u:
        if (h.vars->bytes[0] == 2u) {
            h.setup_party(h.user, kFactoryPresetSpawn);
            h.cursor->sub_step = 2u;
        }
        break;
    case 2u:
        if (h.vars->bytes[0] == kVarFactoryCue25) {
            const u8 slot = h.find_free_spawned(h.user);
            if (slot != kSlotNone) {
                ops.spawn_slug_actor(h.user, slot);
            }
            h.cursor->sub_step = kSubFactoryBattle;
        }
        break;
    case kSubFactoryBattle:
        if (h.vars->bytes[0] == kVarFactoryCue28) {
            h.battle_encounter(h.user, kFactoryEncounterCoord, kFactoryEncounterCoord, kEncounterShroom);
            h.battle_scripted(h.user, static_cast<i32>(kBattleShroom));
            h.cursor->sub_step = kSubFactoryFadeOut;
        }
        break;
    case kSubFactoryFadeOut:
        if (h.vars->bytes[0] == kVarFactoryCue32) {
            h.vars->bytes[0] = 0u;
            h.setup_party(h.user, kFactoryPresetPost);
            h.set_ui_mode(h.user, kUiSlowFadeOut);
            h.cursor->sub_step = kSubFactoryWarp;
        }
        break;
    default:
        StepFactoryBossExit(h);
        break;
    }
}

void StepPlantCamp(Host& h) noexcept {
    switch (h.cursor->sub_step) {
    case 0u:
        h.cursor->sub_step = 1u;
        h.area_change(h.user, static_cast<i32>(kAreaCampBeforeAngelTower), TileHalfCoord(kCampHalfX),
                      TileCoord(kCampTileY), kAreaEntryLoad | kFacingDown);
        break;
    case 1u:
        if (h.vars->bytes[0] == kVarCampXaCue) {
            h.set_ui_mode(h.user, kUiLongFadeOut);
            h.rebuild_party(h.user);
            h.xa_start(h.user, 0, 1);
            h.cursor->sub_step = 2u;
        }
        break;
    case 2u:
        if (h.window_busy(h.user) == 0u) {
            h.set_area_draw_flags(h.user, 0u);
            if (h.xa_idle(h.user) != 0u) {
                h.cursor->sub_step = kSubCampWaitXa;
            }
        }
        break;
    case kSubCampWaitXa:
        h.cursor->sub_step = kSubCampDone;
        h.area_change(h.user, static_cast<i32>(kAreaMomoTowerWorldMap), TileCoord(kTowerMapX), TileCoord(kTowerMapY),
                      kFacingDownRight);
        break;
    case kSubCampDone:
        h.set_flag(h.user, kFlagPlantCampDone);
        h.set_area_draw_flags(h.user, kAreaDrawAll);
        h.set_game_flags(h.user, static_cast<u16>(h.game_flags(h.user) ^ kGameFlagCampXor));
        h.clear_script(h.user);
        h.vars->bytes[0] = 0u;
        ReturnToStart(h);
        break;
    default:
        break;
    }
}

} // namespace bof3::story::momo_tower

namespace bof3::story::ogre_road {

void StepOgreRoadLate(Host& h, const OgreOps& ops) noexcept {
    switch (h.cursor->sub_step) {
    case kSubOgreBattlePrep:
        if ((ops.spawned_flags(h.user, ops.active_cam_slot(h.user)) & kActorInUse) == 0u) {
            const u8 slot = h.find_free_spawned(h.user);
            ops.set_active_cam_slot(h.user, slot);
            if (slot != kSlotNone) {
                ops.spawn_cam_with_angles(h.user, slot, {kOgreCam3AngleX, 0, kAngle45, kOgreCam3Layer});
            }
            h.vars->bytes[0] = static_cast<u8>(h.vars->bytes[0] + 1u);
            h.battle_encounter(h.user, TileCoord(kOgreEncounterTileX), TileCoord(kOgreEncounterTileY),
                               kEncounterWeretiger);
            h.setup_party(h.user, 1);
            h.cursor->sub_step = kSubOgreWaitCam;
        }
        break;
    case kSubOgreWaitCam:
        if ((ops.spawned_flags(h.user, ops.active_cam_slot(h.user)) & kActorInUse) == 0u) {
            h.cursor->sub_step = kSubOgreScripted;
            h.vars->bytes[0] = static_cast<u8>(h.vars->bytes[0] + 1u);
        }
        break;
    case kSubOgreScripted:
        if (h.vars->bytes[0] == kVarOgreBattleCue) {
            h.battle_scripted(h.user, static_cast<i32>(kBattleWeretiger));
            h.cursor->sub_step = kSubOgreWaitDone;
        }
        break;
    case kSubOgreFinish:
        h.vars->bytes[0] = 0u;
        h.clear_script(h.user);
        h.set_flag(h.user, kFlagOgreRoadDone);
        ReturnToStart(h);
        h.set_game_flags(h.user, static_cast<u16>(h.game_flags(h.user) & static_cast<u16>(~kFlagScrollLock)));
        break;
    default:
        break;
    }
}

void StepOgreRoad(Host& h, const OgreOps& ops) noexcept {
    switch (h.cursor->sub_step) {
    case 0u:
        ops.decrescendo_current_bgm(h.user, static_cast<i32>(kBgmCueLevel), kOgreBgmFadeTicks);
        h.cursor->timer = kOgreFadeWaitTicks;
        h.cursor->sub_step = 1u;
        break;
    case 1u: {
        const u16 prev = h.cursor->timer;
        h.cursor->timer = static_cast<u16>(prev - 1u);
        if (prev == 0u) {
            h.bgm_fade_out(h.user, h.bgm_id(h.user), static_cast<i32>(kBgmCueLevel), kOgreBgmFadeTicks);
            h.vars->bytes[0] = 0u;
            h.setup_party(h.user, 0);
            h.cursor->sub_step = 2u;
        }
        break;
    }
    case 2u:
        if (h.vars->bytes[0] == 1u) {
            const u8 slot = h.find_free_spawned(h.user);
            ops.set_active_cam_slot(h.user, slot);
            if (slot != kSlotNone) {
                ops.spawn_cam_with_angles(
                    h.user, slot,
                    {kOgreCam1AngleX, ops.camera_angle_y(h.user), ops.camera_angle_z(h.user), kOgreCam1Layer});
            }
            h.cursor->sub_step = kSubOgreCue4;
        }
        break;
    case kSubOgreCue4:
        if ((ops.spawned_flags(h.user, ops.active_cam_slot(h.user)) & kActorInUse) == 0u) {
            const u8 actor_slot = h.find_free_spawned(h.user);
            if (actor_slot != kSlotNone) {
                ops.spawn_ogre_actor(h.user, actor_slot);
            }
            const u8 cam_slot = h.find_free_spawned(h.user);
            ops.set_active_cam_slot(h.user, cam_slot);
            if (cam_slot != kSlotNone) {
                ops.spawn_cam_with_angles(
                    h.user, cam_slot,
                    {ops.camera_angle_x(h.user), ops.camera_angle_y(h.user), kOgreCam2AngleZ, kOgreCam2Layer});
            }
            h.cursor->sub_step = kSubOgreBattlePrep;
            h.vars->bytes[0] = static_cast<u8>(h.vars->bytes[0] + 1u);
        }
        break;
    default:
        StepOgreRoadLate(h, ops);
        break;
    }
}

} // namespace bof3::story::ogre_road

namespace bof3::story::parch_shisu {

void StepParchIntroFade(Host& h) noexcept {
    switch (h.cursor->sub_step) {
    case kSubParchFadeStart:
        h.set_script(h.user);
        if (h.game_request(h.user) != kRequestMessage) {
            h.set_ui_mode(h.user, kUiLongFadeOut);
            h.seq_fade_out(h.user, 0, 0, kSeqFadeLevel, kSeqFadeTicks);
            h.cursor->sub_step = kSubParchFadeWait;
        }
        break;
    case kSubParchFadeWait:
        if (h.window_busy(h.user) == 0u) {
            h.set_game_request(h.user, kRequestShisu);
            h.set_area_draw_flags(h.user, 0u);
            h.seq_play(h.user, 0, 1, static_cast<i32>(kBgmCueLevel), static_cast<i32>(kBgmCueLevel));
        }
        break;
    case kSubParchFadeWarp:
        if (h.game_request(h.user) == kRequestIdle) {
            h.cursor->sub_step = kSubParchFadeShow;
            h.vars->bytes[0] = 0u;
            h.area_change(h.user, static_cast<i32>(kAreaParch), kParchCoordX, kParchCoordY,
                          kAreaEntryLoad | kFacingUpRight);
        }
        break;
    default:
        break;
    }
}

void StepParchIntro(Host& h) noexcept {
    if (h.cursor->sub_step >= kSubParchFadeStart && h.cursor->sub_step <= kSubParchFadeWarp) {
        StepParchIntroFade(h);
        return;
    }
    switch (h.cursor->sub_step) {
    case 0u:
        if (h.game_request(h.user) != kRequestMessage) {
            h.vars->bytes[0] = 1u;
            h.setup_party(h.user, 1);
            h.cursor->sub_step = 1u;
        }
        break;
    case 1u:
        if (h.vars->bytes[0] == kVarParchIntroCue && h.game_request(h.user) != kRequestMessage) {
            h.set_game_request(h.user, kRequestShisu);
            h.set_area_draw_flags(h.user, 0u);
        }
        break;
    case kSubParchIntroWarp:
        if (h.game_request(h.user) == kRequestIdle) {
            h.cursor->sub_step = kSubParchIntroShow;
            h.vars->bytes[0] = 0u;
            h.set_flag(h.user, kFlagParchIntro);
            h.area_change(h.user, static_cast<i32>(kAreaParch), kParchCoordX, kParchCoordY,
                          kAreaEntryLoad | kFacingUpRight);
        }
        break;
    case kSubParchIntroShow:
    case kSubParchFadeShow:
        h.set_area_draw_flags(h.user, kAreaDrawAll);
        h.cursor->sub_step = static_cast<u8>(h.cursor->sub_step + 1u);
        break;
    case kSubParchIntroEnd:
    case kSubParchFadeEnd:
        if (h.vars->bytes[0] == kVarParchEndCue) {
            FinishScriptAndReset(h, false);
        }
        break;
    default:
        break;
    }
}

void StepParchFailBranch(Host& h, const ParchOps& ops) noexcept {
    switch (h.cursor->sub_step) {
    case kSubParchFailShow:
        h.set_area_draw_flags(h.user, kAreaDrawAll);
        h.cursor->sub_step = kSubParchFailXa1;
        break;
    case kSubParchFailXa1:
        if (h.vars->bytes[0] == 1u) {
            h.xa_start(h.user, kXaFailFirst, 1);
            h.cursor->sub_step = kSubParchFailXa1Wait;
        }
        break;
    case kSubParchFailXa1Wait:
        if (h.xa_idle(h.user) != 0u) {
            h.cursor->sub_step = kSubParchFailXa2;
        }
        break;
    case kSubParchFailXa2:
        if (h.vars->bytes[0] == kVarParchFailXa2) {
            h.xa_start(h.user, kXaFailSecond, 1);
            h.cursor->sub_step = kSubParchFailXa2Wait;
        }
        break;
    case kSubParchFailXa2Wait:
        if (h.xa_idle(h.user) != 0u) {
            h.vars->bytes[0] = kVarParchFailStep;
            h.cursor->sub_step = kSubParchFailFinish;
        }
        break;
    case kSubParchFailFinish:
        if (h.vars->bytes[0] == kVarParchFailDone) {
            ops.lose_ryu_adult_hp(h.user, kMaxHpDrain);
            FinishScriptAndReset(h, false);
        }
        break;
    default:
        break;
    }
}

void StepParchSuccessOutro(Host& h) noexcept {
    switch (h.cursor->sub_step) {
    case kSubParchOkOutro:
        if (h.game_request(h.user) != kRequestMessage) {
            h.cursor->sub_step = kSubParchOkXa;
            h.vars->bytes[2] = 1u;
            h.set_flag(h.user, kFlagParchOk);
            h.area_change(h.user, static_cast<i32>(kAreaParch), kParchCoordX, kParchOutroCoordY,
                          kAreaEntryLoad | kFacingDown);
            h.bgm_play(h.user, kBgmParchOutro, static_cast<i32>(kBgmCueLevel), static_cast<i32>(kBgmCueShape));
        }
        break;
    case kSubParchOkXa:
        if (h.vars->bytes[0] == kVarParchFailXa2) {
            h.bgm_pause(h.user, kBgmParchOutro);
            h.xa_start(h.user, 2, 1);
            h.cursor->sub_step = kSubParchOkXaWait;
        }
        break;
    case kSubParchOkXaWait:
        if (h.xa_idle(h.user) != 0u) {
            h.bgm_resume(h.user, kBgmParchOutro);
            h.cursor->sub_step = kSubParchOkFinish;
        }
        break;
    case kSubParchOkFinish:
        if (h.vars->bytes[0] == kVarParchOkCueA) {
            h.set_flag(h.user, kFlagParchDone);
            FinishScriptAndReset(h, false);
        }
        break;
    default:
        break;
    }
}

void StepParchSuccessBranch(Host& h) noexcept {
    if (h.cursor->sub_step >= kSubParchOkOutro) {
        StepParchSuccessOutro(h);
        return;
    }
    switch (h.cursor->sub_step) {
    case kSubParchOkShow:
        h.set_area_draw_flags(h.user, kAreaDrawAll);
        h.cursor->sub_step = kSubParchOkPlay;
        break;
    case kSubParchOkPlay:
        if (h.vars->bytes[0] == kVarParchOkPlay) {
            h.seq_play(h.user, 0, 1, static_cast<i32>(kBgmCueLevel), static_cast<i32>(kBgmCueLevel));
            h.cursor->sub_step = kSubParchOkFade;
        }
        break;
    case kSubParchOkFade:
        if (h.vars->bytes[0] == kVarParchOkCueA) {
            h.seq_fade_out(h.user, 0, 1, kSeqFadeLevel, kSeqFadeTicks);
            h.vars->bytes[0] = 0u;
            h.cursor->sub_step = kSubParchOkBlackout;
            h.set_ui_mode(h.user, kUiLongFadeOut);
        }
        break;
    case kSubParchOkBlackout:
        if (h.window_busy(h.user) == 0u) {
            h.set_area_draw_flags(h.user, 0u);
            h.cursor->sub_step = kSubParchOkMsg;
        }
        break;
    case kSubParchOkMsg:
        WaitMessage(h, kMsgParchOutro, kSubParchOkOutro);
        break;
    default:
        break;
    }
}

void StepParchShisu(Host& h, const ParchOps& ops) noexcept {
    if (h.cursor->sub_step == kSubParchBranch) {
        if (h.game_request(h.user) != kRequestIdle) {
            return;
        }
        h.vars->bytes[0] = 0u;
        h.set_flag(h.user, kFlagParchIntro);
        if (h.vars->bytes[kVarSlot3] == 1u) {
            h.cursor->sub_step = kSubParchFailShow;
            h.area_change(h.user, static_cast<i32>(kAreaParch), kParchCoordX, kParchCoordY,
                          kAreaEntryLoad | kFacingRight);
            h.set_prev_selection(h.user, kSlotNone);
        } else {
            h.cursor->sub_step = kSubParchOkShow;
            h.area_change(h.user, static_cast<i32>(kAreaParch), kParchCoordX, kParchCoordY,
                          kAreaEntryLoad | kFacingDownRight);
        }
        return;
    }
    if (h.cursor->sub_step < kSubParchBranch) {
        StepParchIntro(h);
    } else if (h.cursor->sub_step < kSubParchOkShow) {
        StepParchFailBranch(h, ops);
    } else {
        StepParchSuccessBranch(h);
    }
}

} // namespace bof3::story::parch_shisu

namespace bof3::story::shisu_voyage {

bool HasAllShisuIngredients(Host& h, const ShisuOps& ops) noexcept {
    return ops.item_count(h.user, kItemCategoryItem, kItemShalySeed, 0) != 0u &&
           ops.item_count(h.user, kItemCategoryItem, kItemVinegar, 0) != 0u &&
           ops.item_count(h.user, kItemCategoryItem, kItemHorseradish, 0) != 0u &&
           ops.item_count(h.user, kItemCategoryItem, kItemMackerel, 0) != 0u;
}

void StepShisuCook(Host& h) noexcept {
    switch (h.cursor->sub_step) {
    case kSubShisuMissing:
        WaitMessage(h, kMsgMissingIngredients, kSubShisuMissingWait);
        break;
    case kSubShisuMissingWait:
        if (h.game_request(h.user) != kRequestMessage && h.vars->bytes[0] == kVarShisuDone) {
            FinishScriptAndReset(h, true);
        }
        break;
    case kSubShisuCook:
        h.vars->bytes[0] = 1u;
        h.setup_party(h.user, kShisuPresetCook);
        h.cursor->sub_step = kSubShisuCookWait;
        break;
    case kSubShisuCookWait:
        if (h.game_request(h.user) != kRequestMessage && h.vars->bytes[0] == kVarShisuCookDone) {
            h.clear_script(h.user);
            h.set_flag(h.user, kFlagShisuDone);
            h.vars->ClearExceptChoice();
            ReturnToStart(h);
        }
        break;
    default:
        break;
    }
}

void StepShisuIngredients(Host& h, const ShisuOps& ops) noexcept {
    switch (h.cursor->sub_step) {
    case 0u:
        if (h.game_request(h.user) != kRequestMessage) {
            h.vars->bytes[0] = 1u;
            h.setup_party(h.user, kShisuPresetInit);
            h.cursor->sub_step = 1u;
        }
        break;
    case 1u:
        if (h.vars->bytes[0] == kVarShisuDone) {
            h.set_flag(h.user, kFlagShisuInit);
            h.clear_script(h.user);
            h.vars->ClearExceptChoice();
            ReturnToStart(h);
        }
        break;
    case kSubShisuCheck:
        if (h.game_request(h.user) != kRequestMessage) {
            h.cursor->sub_step = HasAllShisuIngredients(h, ops) ? kSubShisuCook : kSubShisuMissing;
        }
        break;
    default:
        StepShisuCook(h);
        break;
    }
}

void StepBoatVoyageFade(Host& h) noexcept {
    switch (h.cursor->sub_step) {
    case kSubBoatWarp:
        if (h.vars->bytes[0] == 2u) {
            h.vars->bytes[0] = 0u;
            h.vars->bytes[2] = 2u;
            h.cursor->sub_step = kSubBoatArrival;
            h.area_change(h.user, static_cast<i32>(kAreaZigBoat), kBoatDeckX, kBoatDeckY,
                          kAreaEntryLoad | kFacingRight);
            h.set_entry_mode(h.user, kSlotNone);
        }
        break;
    case kSubBoatArrival:
        if (h.vars->bytes[0] == 1u) {
            h.vars->bytes[0] = 0u;
            h.vars->bytes[2] = 0u;
            h.cursor->sub_step = kSubBoatStep5;
            h.area_change(h.user, static_cast<i32>(kAreaZigBoatArrival), kBoatArrivalX, kBoatArrivalY, kAreaEntryLoad);
            h.set_prev_selection(h.user, kPrevBoatArrival);
        }
        break;
    case kSubBoatStep5:
    case kSubBoatStep6:
    case kSubBoatStep7:
        h.cursor->sub_step = static_cast<u8>(h.cursor->sub_step + 1u);
        break;
    default:
        break;
    }
}

void StepBoatVoyageEarly(Host& h, const BoatOps& ops) noexcept {
    if (h.cursor->sub_step == kSubBoatArrival && h.vars->bytes[0] == 1u) {
        ops.reset_camera_offset_y(h.user);
    }
    if (h.cursor->sub_step >= kSubBoatWarp) {
        StepBoatVoyageFade(h);
        return;
    }
    switch (h.cursor->sub_step) {
    case 0u: {
        h.set_game_flags(h.user, static_cast<u16>(h.game_flags(h.user) | kFlagScrollLock));
        h.cursor->sub_step = 1u;
        const u8 f = ops.lead_facing(h.user);
        if (f == kFacingDownLeft) {
            h.setup_party(h.user, kBoatPresetDownLeft);
        } else if (f == kFacingLeft) {
            h.setup_party(h.user, 1);
        } else if (f == kFacingUpLeft) {
            h.setup_party(h.user, kBoatPresetUpLeft);
        }
        break;
    }
    case 1u:
        if (h.vars->bytes[0] == 1u) {
            h.set_ui_mode(h.user, kUiLongFadeOut);
            h.cursor->sub_step = 2u;
        }
        break;
    case 2u:
        if (h.window_busy(h.user) == 0u) {
            h.set_area_draw_flags(h.user, 0u);
            h.cursor->sub_step = kSubBoatWarp;
        }
        break;
    default:
        break;
    }
}

void StepBoatVoyageEnd(Host& h) noexcept {
    switch (h.cursor->sub_step) {
    case kSubBoatBlackout:
        if (h.window_busy(h.user) == 0u) {
            h.set_area_draw_flags(h.user, 0u);
            h.cursor->sub_step = kSubBoatReturn;
        }
        break;
    case kSubBoatReturn:
        if (h.vars->bytes[0] == kVarBoatCue3) {
            h.vars->bytes[2] = kVarBoatCue3;
            h.vars->bytes[0] = 0u;
            h.cursor->sub_step = kSubBoatFinish;
            h.set_flag(h.user, kFlagBoatStep2);
            h.area_change(h.user, static_cast<i32>(kAreaZigBoat), kBoatReturnX, kBoatReturnY,
                          kAreaEntryLoad | kFacingDownLeft);
        }
        break;
    case kSubBoatFinish:
        if (h.vars->bytes[0] == kVarBoatDoneCue) {
            h.set_flag(h.user, kFlagBoatStep0);
            h.set_flag(h.user, kFlagBoatStep4);
            h.set_game_flags(h.user, static_cast<u16>(h.game_flags(h.user) ^ kFlagScrollLock));
            FinishScriptAndReset(h, true);
        }
        break;
    case kSubBoatMsgA:
        WaitMessage(h, kMsgBoatA, kSubBoatMsgWait);
        break;
    case kSubBoatMsgWait:
        if (h.game_request(h.user) != kRequestMessage) {
            h.clear_script(h.user);
            ReturnToStart(h);
        }
        break;
    case kSubBoatMsgB:
        WaitMessage(h, kMsgBoatB, kSubBoatMsgWait);
        break;
    default:
        break;
    }
}

void StepBoatVoyageLate(Host& h, const BoatOps& ops) noexcept {
    if (h.cursor->sub_step >= kSubBoatBlackout) {
        StepBoatVoyageEnd(h);
        return;
    }
    switch (h.cursor->sub_step) {
    case kSubBoatDeck:
        if (h.vars->bytes[0] == 1u) {
            h.vars->bytes[0] = 0u;
            h.cursor->sub_step = kSubBoatDeck2;
            h.set_flag(h.user, kFlagBoatStep1);
            h.area_change(h.user, static_cast<i32>(kAreaZigBoat), kBoatDeckX, kBoatDeckY,
                          kAreaEntryLoad | kFacingDownRight);
        }
        break;
    case kSubBoatDeck2:
        if (h.vars->bytes[0] == 2u) {
            h.vars->bytes[0] = 0u;
            h.vars->bytes[2] = 1u;
            h.cursor->sub_step = kSubBoatScroll;
            h.area_change(h.user, static_cast<i32>(kAreaZigBoat), kBoatMidX, kBoatMidY, kAreaEntryLoad | kFacingDown);
        }
        break;
    case kSubBoatScroll:
        h.start_scroll(h.user, 0);
        h.advance_scroll(h.user, kBoatScrollAdvance);
        ops.reset_camera_offset_y(h.user);
        h.cursor->sub_step = kSubBoatCamWait;
        break;
    case kSubBoatCamWait:
        if (ops.camera_moving(h.user) == 0u) {
            h.vars->bytes[0] = 1u;
            h.cursor->sub_step = kSubBoatFadeOut;
        }
        [[fallthrough]];
    case kSubBoatFadeOut:
        if (h.vars->bytes[0] == 2u) {
            h.set_ui_mode(h.user, kUiLongFadeOut);
            h.cursor->sub_step = kSubBoatBlackout;
        }
        break;
    default:
        break;
    }
}

void StepBoatVoyage(Host& h, const BoatOps& ops) noexcept {
    if (h.cursor->sub_step <= kSubBoatStep7) {
        StepBoatVoyageEarly(h, ops);
    } else {
        StepBoatVoyageLate(h, ops);
    }
}

void StepBoatArrival(Host& h) noexcept {
    if (h.cursor->sub_step == 0u) {
        if (h.game_request(h.user) != kRequestMessage) {
            h.vars->bytes[0] = 1u;
            h.setup_party(h.user, 0);
            h.cursor->sub_step = 1u;
        }
    } else if (h.cursor->sub_step == 1u && h.vars->bytes[0] == kVarBoatCue3) {
        h.set_flag(h.user, kFlagBoatArrival);
        h.clear_script(h.user);
        ReturnToStart(h);
    }
}

} // namespace bof3::story::shisu_voyage
