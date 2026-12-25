#pragma once

// [bof3:mcneil_manor.infiltration] Source: SCENA02 (emi/scenario/scena02/00 :: Scene_CheckManorStep)
#include <bof3/story/childhood/manor_roof.hpp>
#include <bof3/systems/core/runtime.hpp>

#include <array>

namespace bof3::story::manor_infiltration {

inline constexpr u32 kMsgCourtyardRetreat = 48u;
inline constexpr u32 kMsgGuardCapture = 22u;

inline constexpr u32 kFlagManorResetBase = 0x24u;
inline constexpr u32 kFlagManorResetGate = 7u;
inline constexpr u32 kFlagManorResetSet = 0x34u;
inline constexpr auto kManorClearGroupA = std::to_array<u32>({0x2Bu, 0x2Cu, 0x3Eu});
inline constexpr std::array<u32, 4> kManorClearGroupB{0x35u, 9u, 0x0Au, 0x0Bu};

inline constexpr u8 kSubCutXaWait = 3u;
inline constexpr u8 kSubCutWarp = 4u;
inline constexpr u8 kSubCutEnd = 5u;
inline constexpr u8 kSubCutLateStart = 10u;
inline constexpr u8 kSubCutLateWarp = 0x0Bu;
inline constexpr u8 kSubCutLateConfirm = 0x0Cu;
inline constexpr u8 kSubRetreatFinish = 3u;
inline constexpr u8 kSubRetreatAlt = 5u;
inline constexpr u8 kSubCaptureFinish = 4u;
inline constexpr u8 kSubCaptureMsg = 3u;

inline constexpr u8 kVarCutEnter = 5u;
inline constexpr u8 kVarCutCancel = 6u;
inline constexpr u8 kVarRetreatYes = 0xBEu;
inline constexpr u8 kVarRetreatNo = 0xBFu;
inline constexpr u8 kVarCaptureReady = 0x21u;
inline constexpr u8 kVar2CutWarp = 4u;
inline constexpr u8 kVar2CaptureInit = 5u;

inline constexpr u32 kFlagCutLateStart = 0x18u;
inline constexpr u32 kFlagRetreatAltVar = 0x3Au;
inline constexpr i32 kCutLatePreset = 0x11;
inline constexpr i32 kSeqFadeLevel = 4;
inline constexpr i32 kSeqFadeTicks = 0x1E;
inline constexpr i32 kCutLateTileX = 0x5C;
inline constexpr i32 kCutLateTileY = 0x48;
inline constexpr i32 kCutLateEntry = 0x93;
inline constexpr i32 kCutEntryTileX = 0x5E;
inline constexpr i32 kCutEntryTileY = 0x49;
inline constexpr i32 kCutEntryRyu = 0x8C;
inline constexpr i32 kCutEntryOther = 0x8D;
inline constexpr i32 kCutEntryFull = 0x8E;
inline constexpr u8 kFullPartySize = 3u;
inline constexpr i32 kBgmCutscene = 0x21;
inline constexpr i32 kRetreatX = 0x110000;
inline constexpr i32 kRetreatY = 0x3E0000;
inline constexpr i32 kRetreatEntry = 0x88;
inline constexpr u8 kPrevManorArea = 0x11u;
inline constexpr u16 kGameFlagManorReturn = 0x80u;
inline constexpr i32 kCapturePreset = 6;
inline constexpr i32 kCaptureTileX = 38;
inline constexpr i32 kCaptureTileY = 25;

inline void ClearManorAreaFlags(Host& h) noexcept {
    h.clear_flag(h.user, kFlagManorResetBase);
    if (h.test_flag(h.user, kFlagManorResetGate) == 0u) {
        return;
    }
    for (u32 bit : kManorClearGroupA) {
        h.clear_flag(h.user, bit);
    }
    h.set_flag(h.user, kFlagManorResetSet);
    for (u32 bit : kManorClearGroupB) {
        h.clear_flag(h.user, bit);
    }
}

inline void StepManorCutsceneLate(Host& h) noexcept {
    switch (h.cursor->sub_step) {
    case kSubCutEnd:
        if (h.vars->bytes[0] == 1u) {
            h.vars->bytes[2] = 0u;
            h.clear_script(h.user);
            ReturnToStart(h);
        }
        break;
    case kSubCutLateStart:
        h.set_script(h.user);
        h.set_game_flags(h.user, static_cast<u16>(h.game_flags(h.user) | kFlagScrollLock));
        h.set_flag(h.user, kFlagCutLateStart);
        h.setup_party(h.user, kCutLatePreset);
        h.cursor->sub_step = kSubCutLateWarp;
        break;
    case kSubCutLateWarp:
        if (h.vars->bytes[0] == 1u) {
            h.vars->bytes[2] = kVar2CutWarp;
            h.cursor->sub_step = kSubCutLateConfirm;
            h.area_change(h.user, static_cast<i32>(kAreaMcneilManor), TileCoord(kCutLateTileX),
                          TileCoord(kCutLateTileY), kCutLateEntry);
        }
        break;
    case kSubCutLateConfirm:
        if (h.vars->bytes[0] == kVarCutEnter && (h.message_flags(h.user) & kFrontendConfirm) != 0u) {
            h.seq_fade_out(h.user, 0, 0, kSeqFadeLevel, kSeqFadeTicks);
            h.rebuild_party(h.user);
            h.cursor->sub_step = 0u;
            h.set_game_flags(h.user, static_cast<u16>(h.game_flags(h.user) ^ kFlagScrollLock));
        }
        if (h.vars->bytes[0] == kVarCutCancel) {
            h.vars->bytes[1] = 0u;
            h.vars->bytes[2] = 0u;
            h.clear_script(h.user);
            ReturnToStart(h);
            h.set_game_flags(h.user, static_cast<u16>(h.game_flags(h.user) ^ kFlagScrollLock));
        }
        break;
    default:
        break;
    }
}

inline void StepManorCutsceneEntry(Host& h) noexcept {
    if (h.cursor->sub_step == 0u) {
        if (h.vars->bytes[0] == kVarCutEnter) {
            h.vars->bytes[0] = 0u;
            h.vars->bytes[2] = 2u;
            h.set_ui_mode(h.user, kUiLongFadeOut);
            h.cursor->sub_step = 1u;
        }
        if (h.vars->bytes[0] == kVarCutCancel) {
            h.vars->bytes[0] = 0u;
            h.vars->bytes[1] = 0u;
            h.vars->bytes[2] = 0u;
            h.clear_script(h.user);
            ReturnToStart(h);
        }
        return;
    }
    if (h.cursor->sub_step == kSubCutWarp) {
        i32 entry = kCutEntryOther;
        if (h.party_size(h.user) == kFullPartySize) {
            entry = kCutEntryFull;
        } else if (h.lead_char_id(h.user) == kCharRyuYoung) {
            entry = kCutEntryRyu;
        }
        h.cursor->sub_step = kSubCutEnd;
        h.area_change(h.user, static_cast<i32>(kAreaMcneilManor), TileCoord(kCutEntryTileX), TileCoord(kCutEntryTileY),
                      entry);
        h.bgm_play(h.user, kBgmCutscene, static_cast<i32>(kBgmCueLevel), static_cast<i32>(kBgmCueShape));
    }
}

inline void StepManorCutscene(Host& h) noexcept {
    switch (h.cursor->sub_step) {
    case 0u:
    case kSubCutWarp:
        StepManorCutsceneEntry(h);
        break;
    case 1u:
        if (h.window_busy(h.user) == 0u) {
            h.set_area_draw_flags(h.user, 0u);
            h.rebuild_party(h.user);
            h.cursor->sub_step = 2u;
            h.seq_fade_out(h.user, 0, 0, kSeqFadeLevel, kSeqFadeTicks);
        }
        break;
    case 2u:
        h.xa_start(h.user, 0, 1);
        h.cursor->sub_step = kSubCutXaWait;
        break;
    case kSubCutXaWait:
        if (h.xa_idle(h.user) != 0u) {
            h.cursor->sub_step = kSubCutWarp;
        }
        break;
    default:
        StepManorCutsceneLate(h);
        break;
    }
}

inline void StepCourtyardRetreat(Host& h) noexcept {
    switch (h.cursor->sub_step) {
    case 0u:
        h.set_script(h.user);
        WaitMessage(h, kMsgCourtyardRetreat, 1u);
        break;
    case 1u:
        if (h.game_request(h.user) != kRequestMessage) {
            if (h.vars->bytes[0] == kVarRetreatYes) {
                h.cursor->sub_step = 2u;
            }
            if (h.vars->bytes[0] == kVarRetreatNo) {
                h.cursor->sub_step = kSubRetreatAlt;
            }
        }
        break;
    case 2u:
        h.vars->bytes[0] = 0u;
        h.cursor->sub_step = kSubRetreatFinish;
        h.area_change(h.user, static_cast<i32>(kAreaMcneilManorArea), kRetreatX, kRetreatY, kRetreatEntry);
        h.set_prev_selection(h.user, kPrevManorArea);
        h.set_game_flags(h.user, static_cast<u16>(h.game_flags(h.user) | kGameFlagManorReturn));
        break;
    case kSubRetreatFinish:
        ClearManorAreaFlags(h);
        h.clear_script(h.user);
        ReturnToStart(h);
        break;
    case kSubRetreatAlt:
        FinishScriptAndReset(h, true);
        h.vars->bytes[1] = h.test_flag(h.user, kFlagRetreatAltVar) == 0u ? 0u : 1u;
        break;
    default:
        break;
    }
}

inline void StepGuardCapture(Host& h) noexcept {
    switch (h.cursor->sub_step) {
    case 0u:
        h.vars->bytes[2] = kVar2CaptureInit;
        h.setup_party(h.user, kCapturePreset);
        h.cursor->sub_step = 1u;
        break;
    case 1u:
        if (h.vars->bytes[0] == kVarCaptureReady) {
            h.set_ui_mode(h.user, kUiLongFadeOut);
            h.cursor->sub_step = 2u;
        }
        break;
    case 2u:
        if (h.window_busy(h.user) == 0u) {
            h.set_area_draw_flags(h.user, 0u);
            WaitMessage(h, kMsgGuardCapture, kSubCaptureMsg);
        }
        break;
    case kSubCaptureMsg:
        if (h.game_request(h.user) != kRequestMessage) {
            h.vars->bytes[2] = 0u;
            h.vars->bytes[0] = 0u;
            h.cursor->sub_step = kSubCaptureFinish;
            h.area_change(h.user, static_cast<i32>(kAreaMcneilManorArea), TileCoord(kCaptureTileX),
                          TileCoord(kCaptureTileY), kAreaEntryLoad | kFacingDownLeft);
            h.set_prev_selection(h.user, kPrevManorArea);
            h.set_game_flags(h.user, static_cast<u16>(h.game_flags(h.user) | kGameFlagManorReturn));
        }
        break;
    case kSubCaptureFinish:
        h.clear_script(h.user);
        ReturnToStart(h);
        ClearManorAreaFlags(h);
        break;
    default:
        break;
    }
}

} // namespace bof3::story::manor_infiltration
