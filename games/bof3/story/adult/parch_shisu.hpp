#pragma once

// [bof3:area.parch_shisu] Source: SHISU (emi/etc/shisu/00 :: Shisu_GetToppingSize, Shisu_ScoreDish)
#include <bof3/systems/core/runtime.hpp>

namespace bof3::story::parch_shisu {

inline constexpr u32 kMsgParchOutro = 64u;

inline constexpr u8 kSubParchIntroWarp = 5u;
inline constexpr u8 kSubParchIntroShow = 6u;
inline constexpr u8 kSubParchIntroEnd = 7u;
inline constexpr u8 kSubParchFadeStart = 10u;
inline constexpr u8 kSubParchFadeWait = 11u;
inline constexpr u8 kSubParchFadeWarp = 12u;
inline constexpr u8 kSubParchFadeShow = 13u;
inline constexpr u8 kSubParchFadeEnd = 14u;
inline constexpr u8 kSubParchBranch = 20u;
inline constexpr u8 kSubParchFailShow = 30u;
inline constexpr u8 kSubParchFailXa1 = 31u;
inline constexpr u8 kSubParchFailXa1Wait = 32u;
inline constexpr u8 kSubParchFailXa2 = 33u;
inline constexpr u8 kSubParchFailXa2Wait = 34u;
inline constexpr u8 kSubParchFailFinish = 35u;
inline constexpr u8 kSubParchOkShow = 40u;
inline constexpr u8 kSubParchOkPlay = 41u;
inline constexpr u8 kSubParchOkFade = 42u;
inline constexpr u8 kSubParchOkBlackout = 43u;
inline constexpr u8 kSubParchOkMsg = 44u;
inline constexpr u8 kSubParchOkOutro = 45u;
inline constexpr u8 kSubParchOkXa = 46u;
inline constexpr u8 kSubParchOkXaWait = 47u;
inline constexpr u8 kSubParchOkFinish = 48u;

inline constexpr i32 kSeqFadeLevel = 4;
inline constexpr i32 kSeqFadeTicks = 0x1E;
inline constexpr i32 kParchCoordX = 0x290000;
inline constexpr i32 kParchCoordY = 0x540000;
inline constexpr i32 kParchOutroCoordY = 0x530000;
inline constexpr u32 kFlagParchIntro = 0x0Au;
inline constexpr u32 kFlagParchOk = 0x0Bu;
inline constexpr u32 kFlagParchDone = 0x0Cu;
inline constexpr u8 kVarParchIntroCue = 7u;
inline constexpr u8 kVarParchEndCue = 3u;
inline constexpr u8 kVarParchFailXa2 = 4u;
inline constexpr u8 kVarParchFailStep = 5u;
inline constexpr u8 kVarParchFailDone = 6u;
inline constexpr u8 kVarParchOkPlay = 5u;
inline constexpr u8 kVarParchOkCueA = 0x0Au;
inline constexpr i32 kXaFailFirst = 7;
inline constexpr i32 kXaFailSecond = 6;
inline constexpr u16 kMaxHpDrain = 0xFFFFu;
inline constexpr i32 kBgmParchOutro = 0x83;

struct ParchOps {
    void (*lose_ryu_adult_hp)(void* user, u16 amount){};
};

inline void StepParchIntroFade(Host& h) noexcept {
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

inline void StepParchIntro(Host& h) noexcept {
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

inline void StepParchFailBranch(Host& h, const ParchOps& ops) noexcept {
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

inline void StepParchSuccessOutro(Host& h) noexcept {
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

inline void StepParchSuccessBranch(Host& h) noexcept {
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

inline void StepParchShisu(Host& h, const ParchOps& ops) noexcept {
    if (h.cursor->sub_step == kSubParchBranch) {
        if (h.game_request(h.user) != kRequestIdle) {
            return;
        }
        h.vars->bytes[0] = 0u;
        h.set_flag(h.user, kFlagParchIntro);
        if (h.vars->bytes[3] == 1u) {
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
