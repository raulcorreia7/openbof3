#pragma once

// [bof3:mcneil_manor.courtyard] Source: SCENA02 (emi/scenario/scena02/00 :: Scene_CheckManorStep)
#include <bof3/systems/core/runtime.hpp>

namespace bof3::story::manor_courtyard {

inline constexpr u32 kMsgApproach = 10u;
inline constexpr u32 kMsgBoundary = 62u;

inline constexpr u8 kSubGatePartyA = 5u;
inline constexpr u8 kSubGateWaitA = 6u;
inline constexpr u8 kSubGatePartyB = 7u;
inline constexpr u8 kSubGateWaitB = 8u;
inline constexpr u8 kSubGateAltWarp = 20u;
inline constexpr u8 kSubCutChoice = 30u;
inline constexpr u8 kSubCutXaStart = 31u;
inline constexpr u8 kSubCutWaitXa = 32u;
inline constexpr u8 kSubCutFadeIn = 33u;
inline constexpr u8 kSubCutMsg = 34u;
inline constexpr u8 kSubCutDone = 35u;

inline constexpr u8 kVarCutProceed = 0x64u;
inline constexpr u8 kVarCutCancel = 0x65u;
inline constexpr u8 kVarApproachReady = 8u;
inline constexpr u8 kVarGateReady = 0x22u;
inline constexpr u8 kVarAltWarpReady = 0x1Eu;
inline constexpr u32 kFlagApproachDone = 4u;
inline constexpr u32 kFlagCourtyardOpen = 5u;
inline constexpr u32 kFlagGateCleared = 6u;
inline constexpr u16 kGameFlagApproachMask = 6u;
inline constexpr u16 kGameFlagGateXor = 0xB0u;
inline constexpr u16 kGameFlagAltXor = 0x80u;
inline constexpr i32 kSeqFadeLevel = 4;
inline constexpr i32 kSeqFadeTicks = 0x1E;
inline constexpr i32 kBgmApproach = 0x11;
inline constexpr i32 kCourtyardTileX = 0x31;
inline constexpr i32 kCourtyardTileY = 0x4B;
inline constexpr i32 kApproachTileX = 0x36;
inline constexpr i32 kApproachTileY = 0x50;
inline constexpr i32 kWallTileX = 44;
inline constexpr i32 kWallTileY = 67;
inline constexpr u8 kFullPartySize = 3u;
inline constexpr i32 kAltEntryFallback = 0x8B;

inline void CompleteCourtyardGate(Host& h, u16 flag_xor, bool set_request_type) noexcept {
    h.clear_script(h.user);
    h.vars->bytes[1] = 0u;
    h.vars->bytes[2] = 0u;
    ReturnToStart(h);
    h.set_flag(h.user, kFlagCourtyardOpen);
    h.set_flag(h.user, kFlagGateCleared);
    h.set_game_flags(h.user, static_cast<u16>(h.game_flags(h.user) ^ flag_xor));
    h.area_change(h.user, static_cast<i32>(kAreaMcneilManorCourtyard), TileCoord(kCourtyardTileX),
                  TileCoord(kCourtyardTileY), kAreaEntryLoad | kFacingDown);
    if (set_request_type) {
        h.set_request_type(h.user, 1u);
    }
}

inline void StepApproachCutscene(Host& h) noexcept {
    switch (h.cursor->sub_step) {
    case kSubCutChoice:
        if (h.game_request(h.user) == kRequestMessage) {
            break;
        }
        if (h.vars->bytes[0] == kVarCutProceed) {
            h.vars->bytes[0] = 0u;
            h.cursor->sub_step = kSubCutXaStart;
            h.set_ui_mode(h.user, kUiLongFadeOut);
            h.rebuild_party(h.user);
            h.seq_fade_out(h.user, 0, 1, kSeqFadeLevel, kSeqFadeTicks);
        } else if (h.vars->bytes[0] == kVarCutCancel) {
            h.clear_script(h.user);
            h.vars->bytes[0] = 0u;
            ReturnToStart(h);
        }
        break;
    case kSubCutXaStart:
        h.xa_start(h.user, 0, 1);
        h.cursor->sub_step = kSubCutWaitXa;
        break;
    case kSubCutWaitXa:
        if (h.window_busy(h.user) != 0u) {
            break;
        }
        h.set_area_draw_flags(h.user, 0u);
        if (h.xa_idle(h.user) != 0u) {
            h.cursor->sub_step = kSubCutFadeIn;
        }
        break;
    case kSubCutFadeIn:
        h.set_ui_mode(h.user, kUiLongFadeIn);
        h.set_area_draw_flags(h.user, kAreaDrawAll);
        h.cursor->sub_step = kSubCutMsg;
        break;
    case kSubCutMsg:
        if (h.window_busy(h.user) == 0u) {
            h.bgm_play(h.user, kBgmApproach, static_cast<i32>(kBgmCueLevel), static_cast<i32>(kBgmCueShape));
            WaitMessage(h, kMsgApproach, kSubCutDone);
        }
        break;
    case kSubCutDone:
        if (h.game_request(h.user) != kRequestMessage) {
            h.clear_script(h.user);
            ReturnToStart(h);
        }
        break;
    default:
        break;
    }
}

inline void StepManorApproach(Host& h) noexcept {
    switch (h.cursor->sub_step) {
    case 0u:
        h.cursor->sub_step = 1u;
        h.area_change(h.user, static_cast<i32>(kAreaMcneilManorArea), TileCoord(kApproachTileX),
                      TileCoord(kApproachTileY), kAreaEntryLoad);
        break;
    case 1u:
        h.set_area_draw_flags(h.user, kAreaDrawAll);
        h.cursor->sub_step = 2u;
        break;
    case 2u:
        if (h.vars->bytes[0] == kVarApproachReady) {
            h.set_game_flags(h.user, static_cast<u16>(h.game_flags(h.user) | kGameFlagApproachMask));
            h.clear_script(h.user);
            h.vars->bytes[1] = 0u;
            h.vars->bytes[2] = 0u;
            ReturnToStart(h);
            h.set_flag(h.user, kFlagApproachDone);
        }
        break;
    case kSubGatePartyA:
    case kSubGatePartyB:
        h.setup_party(h.user, h.cursor->sub_step == kSubGatePartyA ? 1 : 2);
        h.cursor->sub_step = static_cast<u8>(h.cursor->sub_step + 1u);
        break;
    case kSubGateWaitA:
    case kSubGateWaitB:
        if (h.vars->bytes[0] == kVarGateReady) {
            CompleteCourtyardGate(h, kGameFlagGateXor, false);
        }
        break;
    case kSubGateAltWarp:
        if (h.vars->bytes[0] == kVarAltWarpReady) {
            h.vars->bytes[2] = 0u;
            ReturnToStart(h);
            h.set_game_flags(h.user, static_cast<u16>(h.game_flags(h.user) ^ kGameFlagAltXor));
            const i32 entry =
                h.party_size(h.user) == kFullPartySize ? (kAreaEntryLoad | kFacingDown) : kAltEntryFallback;
            h.area_change(h.user, static_cast<i32>(kAreaMcneilManorCourtyard), TileCoord(kCourtyardTileX),
                          TileCoord(kCourtyardTileY), entry);
        }
        break;
    default:
        StepApproachCutscene(h);
        break;
    }
}

inline void StepWallInfiltration(Host& h) noexcept {
    switch (h.cursor->sub_step) {
    case 0u:
        h.cursor->sub_step = 1u;
        h.area_change(h.user, static_cast<i32>(kAreaMcneilManorArea), TileCoord(kWallTileX), TileCoord(kWallTileY),
                      kAreaEntryLoad);
        break;
    case 1u:
        if (h.vars->bytes[0] == kVarApproachReady) {
            h.set_game_flags(h.user, static_cast<u16>(h.game_flags(h.user) | kGameFlagApproachMask));
            h.clear_script(h.user);
            h.vars->bytes[1] = 0u;
            h.vars->bytes[2] = 0u;
            ReturnToStart(h);
            h.set_flag(h.user, kFlagApproachDone);
        }
        break;
    case kSubGatePartyA:
    case kSubGatePartyB:
        h.setup_party(h.user, h.cursor->sub_step == kSubGatePartyA ? 1 : 2);
        h.cursor->sub_step = static_cast<u8>(h.cursor->sub_step + 1u);
        break;
    case kSubGateWaitA:
    case kSubGateWaitB:
        if (h.vars->bytes[0] == kVarGateReady) {
            CompleteCourtyardGate(h, kGameFlagAltXor, true);
        }
        break;
    default:
        break;
    }
}

inline void ShowBoundaryWarning(Host& h) noexcept {
    ShowWarningStep(h, kMsgBoundary, 0);
}

} // namespace bof3::story::manor_courtyard
