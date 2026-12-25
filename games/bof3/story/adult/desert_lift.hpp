#pragma once

// [bof3:caer_xhan.lift] Source: SCENA14 (emi/scenario/scena14/00 :: Scene_Scenario14TestStepTrigger)
#include <bof3/story/adult/desert_oasis.hpp>
#include <bof3/systems/core/runtime.hpp>

namespace bof3::story::desert_lift {

inline constexpr u32 kMsgLiftStart = 1u;
inline constexpr u32 kMsgLiftEnd = 2u;
inline constexpr u32 kMsgLiftPrompt = 20u;

inline constexpr u8 kSubLiftSetupParty = 10u;
inline constexpr u8 kSubLiftWaitFadeCue = 11u;
inline constexpr u8 kSubLiftPromptMsg = 12u;
inline constexpr u8 kSubLiftWaitPrompt = 13u;
inline constexpr u8 kSubLiftBoard = 14u;
inline constexpr u8 kSubLiftRideFadeIn = 15u;
inline constexpr u8 kSubLiftRideMsg = 16u;
inline constexpr u8 kSubLiftRideScroll = 17u;
inline constexpr u8 kSubLiftRideCam = 18u;
inline constexpr u8 kSubLiftRideFadeOut = 19u;
inline constexpr u8 kSubLiftEndMsg = 20u;
inline constexpr u8 kSubLiftEndWaitMsg = 21u;
inline constexpr u8 kSubLiftEndWarp = 22u;
inline constexpr u8 kSubLiftEndFadeIn = 23u;
inline constexpr u8 kSubLiftEndFinish = 24u;

inline constexpr i32 kLiftPartyPreset = 3;
inline constexpr u8 kVar3FadeCue = 0x18u;
inline constexpr u8 kVar3WarpCue = 0x20u;
inline constexpr u8 kVar3FinishCue = 0x31u;
inline constexpr u32 kEventLiftBoarded = 0x46u;
inline constexpr u32 kFlagLiftSetup = 0x10u;
inline constexpr u32 kFlagLiftDone = 0x11u;
inline constexpr u8 kPrevLiftBoard = 0x27u;
inline constexpr i32 kStationEntryFlags = 0x8A;
inline constexpr i32 kBgmStationArrival = 0x8C;
inline constexpr u16 kLiftRideWaitTicks = 80u;
inline constexpr i16 kLiftCamSetupX = -0x344;
inline constexpr i16 kLiftCamSetupZ = 0x284;
inline constexpr i16 kLiftCamSecondX = -0x2AA;
inline constexpr u8 kLiftCamSetupLayer = 0x98u;
inline constexpr i16 kLiftCamRideX = -0x4BA;
inline constexpr i16 kLiftCamRideZ = 0x360;
inline constexpr u8 kLiftCamRideLayer = 0x78u;
inline constexpr i32 kLiftSetupTileX = 24;
inline constexpr i32 kLiftSetupHalfY = 38;
inline constexpr i32 kLiftBoardTileX = 28;
inline constexpr i32 kLiftBoardTileY = 12;
inline constexpr i32 kStationTileX = 40;
inline constexpr i32 kStationTileY = 99;

struct LiftOps {
    u8 (*spawn_lift_camera)(void* user, i16 angle_x, i16 angle_z, u8 layer){};
    void (*set_scene_event_flag)(void* user, u32 bit){};
    u8 (*actor_slot)(void* user){};
    void (*set_actor_slot)(void* user, u8 slot){};
    void (*spawn_lift_actor)(void* user, u8 slot){};
    void (*set_lift_actor_mode)(void* user, u8 slot, u8 mode){};
    void (*halve_camera_speed)(void* user){};
    void (*bgm_request)(void* user, i32 id){};
    u8 (*emi_ready)(void* user){};
    void (*wrap_lift_scroll)(void* user){};
};

inline void StepCaerXhanLiftRide(Host& h, const LiftOps& ops) noexcept {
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

inline void StepCaerXhanLiftEnd(Host& h, const LiftOps& ops) noexcept {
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
        h.vars->bytes[3] = kVar3WarpCue;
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
        if (h.vars->bytes[3] == kVar3FinishCue && ops.emi_ready(h.user) != 0u) {
            h.vars->bytes[3] = static_cast<u8>(h.vars->bytes[3] + 1u);
            h.set_flag(h.user, kFlagLiftDone);
            ReturnToStart(h);
        }
        break;
    default:
        break;
    }
}

inline void StepCaerXhanLiftSetup(Host& h, const LiftOps& ops) noexcept {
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

inline void StepCaerXhanLift(Host& h, const LiftOps& ops) noexcept {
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
        if (h.vars->bytes[3] == kVar3FadeCue) {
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
