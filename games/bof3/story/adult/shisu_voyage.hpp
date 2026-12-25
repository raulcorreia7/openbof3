#pragma once

// [bof3:black_ship] Source: SCENA11 / SCENA12 (emi/scenario/scena12/00 :: Scene_Scenario12TestStepTrigger,
// Scene_CheckBoostConsole)
#include <bof3/systems/core/runtime.hpp>

namespace bof3::story::shisu_voyage {

inline constexpr u32 kMsgBoatA = 6u;
inline constexpr u32 kMsgBoatB = 7u;
inline constexpr u32 kMsgMissingIngredients = 53u;

inline constexpr u8 kSubShisuCheck = 10u;
inline constexpr u8 kSubShisuMissing = 11u;
inline constexpr u8 kSubShisuMissingWait = 12u;
inline constexpr u8 kSubShisuCook = 15u;
inline constexpr u8 kSubShisuCookWait = 16u;

inline constexpr u8 kSubBoatWarp = 3u;
inline constexpr u8 kSubBoatArrival = 4u;
inline constexpr u8 kSubBoatStep5 = 5u;
inline constexpr u8 kSubBoatStep6 = 6u;
inline constexpr u8 kSubBoatStep7 = 7u;
inline constexpr u8 kSubBoatDeck = 8u;
inline constexpr u8 kSubBoatDeck2 = 9u;
inline constexpr u8 kSubBoatScroll = 10u;
inline constexpr u8 kSubBoatCamWait = 11u;
inline constexpr u8 kSubBoatFadeOut = 12u;
inline constexpr u8 kSubBoatBlackout = 13u;
inline constexpr u8 kSubBoatReturn = 14u;
inline constexpr u8 kSubBoatFinish = 15u;
inline constexpr u8 kSubBoatMsgA = 0x32u;
inline constexpr u8 kSubBoatMsgWait = 0x33u;
inline constexpr u8 kSubBoatMsgB = 0x3Cu;

inline constexpr i32 kShisuPresetInit = 4;
inline constexpr i32 kShisuPresetCook = 5;
inline constexpr u8 kVarShisuDone = 6u;
inline constexpr u8 kVarShisuCookDone = 5u;
inline constexpr u32 kFlagShisuInit = 6u;
inline constexpr u32 kFlagShisuDone = 9u;

inline constexpr i32 kBoatPresetDownLeft = 3;
inline constexpr i32 kBoatPresetUpLeft = 4;
inline constexpr i32 kBoatDeckX = 0x50000;
inline constexpr i32 kBoatDeckY = 0x5D0000;
inline constexpr i32 kBoatArrivalX = 0x190000;
inline constexpr i32 kBoatArrivalY = 0x190000;
inline constexpr u8 kPrevBoatArrival = 0x92u;
inline constexpr i32 kBoatMidX = 0x200000;
inline constexpr i32 kBoatMidY = 0x2F0000;
inline constexpr i32 kBoatReturnX = 0x70000;
inline constexpr i32 kBoatReturnY = 0x5C0000;
inline constexpr i32 kBoatScrollAdvance = 0x498;
inline constexpr u8 kVarBoatCue3 = 3u;
inline constexpr u8 kVarBoatDoneCue = 0x14u;
inline constexpr u32 kFlagBoatStep0 = 0u;
inline constexpr u32 kFlagBoatStep1 = 1u;
inline constexpr u32 kFlagBoatStep2 = 2u;
inline constexpr u32 kFlagBoatStep4 = 4u;
inline constexpr u32 kFlagBoatArrival = 5u;

struct ShisuOps {
    u16 (*item_count)(void* user, u32 category, u32 item_id, i32 mode){};
};

struct BoatOps {
    u8 (*lead_facing)(void* user){};
    void (*reset_camera_offset_y)(void* user){};
    u8 (*camera_moving)(void* user){};
};

inline bool HasAllShisuIngredients(Host& h, const ShisuOps& ops) noexcept {
    return ops.item_count(h.user, kItemCategoryItem, kItemShalySeed, 0) != 0u &&
           ops.item_count(h.user, kItemCategoryItem, kItemVinegar, 0) != 0u &&
           ops.item_count(h.user, kItemCategoryItem, kItemHorseradish, 0) != 0u &&
           ops.item_count(h.user, kItemCategoryItem, kItemMackerel, 0) != 0u;
}

inline void StepShisuCook(Host& h) noexcept {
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

inline void StepShisuIngredients(Host& h, const ShisuOps& ops) noexcept {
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

inline void StepBoatVoyageFade(Host& h) noexcept {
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

inline void StepBoatVoyageEarly(Host& h, const BoatOps& ops) noexcept {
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

inline void StepBoatVoyageEnd(Host& h) noexcept {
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

inline void StepBoatVoyageLate(Host& h, const BoatOps& ops) noexcept {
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

inline void StepBoatVoyage(Host& h, const BoatOps& ops) noexcept {
    if (h.cursor->sub_step <= kSubBoatStep7) {
        StepBoatVoyageEarly(h, ops);
    } else {
        StepBoatVoyageLate(h, ops);
    }
}

inline void StepBoatArrival(Host& h) noexcept {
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
