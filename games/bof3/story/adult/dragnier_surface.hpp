#pragma once

// [bof3:dragnier.surface] Source: SCENA13 (emi/scenario/scena13/00 :: Scene_Scenario13TestStepTrigger)
#include <bof3/systems/core/runtime.hpp>

namespace bof3::story::dragnier_surface {

inline constexpr u32 kMsgDragnierA = 20u;
inline constexpr u32 kMsgDragnierB = 38u;
inline constexpr u32 kMsgDragnierC = 42u;

inline constexpr u8 kSubSetup = 0u;
inline constexpr u8 kSubWaitCamCue = 1u;
inline constexpr u8 kSubWaitCamActor = 2u;
inline constexpr u8 kSubWarpOverlook = 3u;
inline constexpr u8 kSubWarpPlaza = 4u;
inline constexpr u8 kSubWaitPlazaFade = 5u;
inline constexpr u8 kSubDelayCut = 6u;
inline constexpr u8 kSubWaitCutActor = 7u;
inline constexpr u8 kSubSpawnNpc = 8u;
inline constexpr u8 kSubFadeToMsg = 9u;
inline constexpr u8 kSubWaitBlackout = 10u;
inline constexpr u8 kSubDelayMsgA = 11u;
inline constexpr u8 kSubAfterMsgA = 12u;
inline constexpr u8 kSubFadeInMid = 13u;
inline constexpr u8 kSubWaitMidFade = 14u;
inline constexpr u8 kSubFinishMid = 15u;
inline constexpr u8 kSubMsgB = 20u;
inline constexpr u8 kSubWaitMsgB = 21u;
inline constexpr u8 kSubAfterMsgCTrigger = 25u;
inline constexpr u8 kSubWarpEnding = 26u;
inline constexpr u8 kSubWaitMsgC = 27u;
inline constexpr u8 kSubAfterMsgC = 28u;
inline constexpr u8 kSubWaitFinalCue = 29u;
inline constexpr u8 kSubFinishLate = 30u;

inline constexpr u8 kVarCamCue = 7u;
inline constexpr u8 kVarOverlookCue = 0x0Eu;
inline constexpr u8 kVarPlazaCue = 0x0Du;
inline constexpr u8 kVarSpawnNpcCue = 0x0Bu;
inline constexpr u8 kVarFadeOutCue = 0x0Cu;
inline constexpr u8 kVarLateFinishCue = 0x0Au;

inline constexpr u32 kFlagStage11 = 0x11u;
inline constexpr u32 kFlagStage12 = 0x12u;
inline constexpr u32 kFlagStage14 = 0x14u;
inline constexpr u32 kFlagStage15 = 0x15u;
inline constexpr u32 kFlagStage16 = 0x16u;
inline constexpr u32 kFlagLayer20 = 0x20u;
inline constexpr u32 kFlagLayer21 = 0x21u;
inline constexpr u32 kFlagLayer22 = 0x22u;
inline constexpr u16 kGameFlagSceneLock = 0x10u;
inline constexpr u16 kFadeWaitTicks = 60u;
inline constexpr u8 kCamLayer20 = 0x20u;
inline constexpr u8 kActorTypeElderGuide = 0x81u;
inline constexpr u32 kSeMsgReveal = 5u;
inline constexpr i16 kCutCamAngleX = -0x1CE;
inline constexpr i16 kCutCamOffsetZ = -0x780;

inline constexpr i32 kStartX = 0x3A8000;
inline constexpr i32 kStartY = 0x1F8000;
inline constexpr i32 kOverlookX = 0x98000;
inline constexpr i32 kOverlookY = 0x518000;
inline constexpr i32 kOverlookEntry = 0x28;
inline constexpr i32 kPlazaX = 0x350000;
inline constexpr i32 kPlazaY = 0x330000;
inline constexpr i32 kMidEndX = 0x90000;
inline constexpr i32 kMidEndY = 0x4C0000;
inline constexpr i32 kLateWarpX = 0x78000;
inline constexpr i32 kLateWarpY = 0x508000;
inline constexpr i32 kLateWarpEntry = 0x88;
inline constexpr i32 kFinalWarpX = 0xC8000;
inline constexpr i32 kFinalWarpY = 0x218000;
inline constexpr i32 kFinalWarpEntry = 0x89;
inline constexpr i32 kLateScenarioId = 7;

struct DragnierOps {
    u8 (*actor_slot)(void* user){};
    void (*set_actor_slot)(void* user, u8 slot){};
    u8 (*spawned_flags)(void* user, u8 slot){};
    void (*spawn_cam_current)(void* user, u8 slot, i32 angle_z, u8 layer){};
    void (*spawn_cut_actor)(void* user, u8 slot){};
    void (*spawn_typed_actor)(void* user, u8 slot, u8 type){};
    void (*set_cam_tilt)(void* user, i16 angle_x, i16 offset_z){};
    void (*snap_member2_from_script_actor)(void* user){};
};

inline void StepDragnierEarlyCut(Host& h, const DragnierOps& ops) noexcept {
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

inline void StepDragnierEarly(Host& h, const DragnierOps& ops) noexcept {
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

inline void StepDragnierMidFade(Host& h) noexcept {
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

inline void StepDragnierMid(Host& h, const DragnierOps& ops) noexcept {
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

inline void StepDragnierLateEnd(Host& h) noexcept {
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

inline void StepDragnierLate(Host& h, const DragnierOps& ops) noexcept {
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

inline void StepDragnierSurface(Host& h, const DragnierOps& ops) noexcept {
    if (h.cursor->sub_step <= kSubDelayCut) {
        StepDragnierEarly(h, ops);
    } else if (h.cursor->sub_step <= kSubFinishMid) {
        StepDragnierMid(h, ops);
    } else {
        StepDragnierLate(h, ops);
    }
}

} // namespace bof3::story::dragnier_surface
