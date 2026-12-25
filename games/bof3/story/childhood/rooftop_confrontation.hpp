#pragma once

// [bof3:mcneil_manor.rooftop] Source: SCENA02 / BOSS013 (emi/scenario/scena02/00 :: Boss013_BalioSunder)
#include <bof3/systems/core/runtime.hpp>

namespace bof3::story::rooftop_confrontation {

inline constexpr u32 kMsgEscape = 19u;

inline constexpr u8 kSubRoofWaitFirst = 3u;
inline constexpr u8 kSubRoofTurnBack = 4u;
inline constexpr u8 kSubRoofWaitSecond = 5u;
inline constexpr u8 kSubEscapeStart = 6u;
inline constexpr u8 kSubEscapeWarp = 14u;
inline constexpr u8 kSubEscapeXa = 15u;
inline constexpr u8 kSubEscapeDelay = 16u;
inline constexpr u8 kSubEscapeFadeIn = 17u;
inline constexpr u8 kSubEscapeBgm = 18u;
inline constexpr u8 kSubEscapeDone = 19u;
inline constexpr u8 kSubNueScroll = 55u;
inline constexpr u8 kSubNueEncounter = 56u;
inline constexpr u8 kSubNueScripted = 57u;
inline constexpr u8 kSubNueClearFlag = 58u;
inline constexpr u8 kSubNueSignal = 59u;
inline constexpr u8 kSubNueFinish = 60u;

inline constexpr u8 kVarRoofCue3 = 3u;
inline constexpr u8 kVarRoofCue5 = 5u;
inline constexpr u8 kVarRoofCue6 = 6u;
inline constexpr u8 kVarRoofCue8 = 8u;
inline constexpr u8 kVarRoofCue15 = 15u;
inline constexpr u8 kVarEscapeCue0B = 0x0Bu;
inline constexpr u8 kVarEscapeCue12 = 0x12u;
inline constexpr u8 kVarEscapeCue14 = 0x14u;
inline constexpr u8 kVarNueCue1F = 0x1Fu;
inline constexpr u8 kVarNueCue20 = 0x20u;
inline constexpr u8 kVarNueCue23 = 0x23u;
inline constexpr u8 kVarNueCue24 = 0x24u;
inline constexpr u8 kVarNueCue40 = 40u;
inline constexpr u8 kVar2EscapeMount = 3u;
inline constexpr u8 kVar2EscapeCliff = 4u;
inline constexpr u8 kVar2EscapeEnd = 7u;
inline constexpr i8 kStepPostEscape = 8;

inline constexpr i32 kRoofTriggerMinX = 0x1B;
inline constexpr i32 kRoofTriggerMaxX = 0x1C;
inline constexpr i32 kRoofTriggerMaxY = 0x24;
inline constexpr i32 kRoofPresetStart = 6;
inline constexpr i32 kRoofCamTargetLeft = -0x5A;
inline constexpr i32 kRoofCamTargetRight = -0x3C;
inline constexpr u16 kRoofShortWaitTicks = 110u;
inline constexpr u16 kRoofLongWaitTicks = 180u;
inline constexpr u16 kEscapeDelayTicks = 120u;
inline constexpr u32 kSeRoofImpact = 7u;
inline constexpr u32 kSeEscapeLanding = 4u;
inline constexpr u32 kFlagEscapeStarted = 9u;
inline constexpr u32 kFlagNueCleared = 10u;
inline constexpr i32 kMountWarpTileX = 0x48;
inline constexpr i32 kMountWarpTileY = 6;
inline constexpr i32 kCliffWarpTileX = 0x4B;
inline constexpr i32 kCliffWarpTileY = 5;
inline constexpr i32 kCliffEntryFlags = 0x88;
inline constexpr i32 kBgmEscape = 0x1D;
inline constexpr u16 kGameFlagEscape = 0x80u;
inline constexpr i32 kNueTileX = 30;
inline constexpr i32 kNueTileY = 26;

struct RooftopOps {
    i32 (*lead_tile_x)(void* user){};
    i32 (*lead_tile_y)(void* user){};
    void (*init_voice23)(void* user){};
    void (*set_scene_mode)(void* user, u8 mode){};
    i32 (*camera_turn_x)(void* user, i32 target, i32 step){};
};

inline void StepEscapeSequence(Host& h) noexcept {
    switch (h.cursor->sub_step) {
    case kSubEscapeStart:
        if (h.vars->bytes[0] == kVarEscapeCue12) {
            h.vars->bytes[2] = kVar2EscapeMount;
            h.cursor->sub_step = kSubEscapeWarp;
            h.cursor->flags = static_cast<u8>(h.cursor->flags | 1u);
            h.set_flag(h.user, kFlagEscapeStarted);
            h.area_change(h.user, static_cast<i32>(kAreaMountGlaus), TileCoord(kMountWarpTileX),
                          TileCoord(kMountWarpTileY), kAreaEntryLoad | kFacingLeft);
        }
        break;
    case kSubEscapeWarp:
        if (h.vars->bytes[0] == kVarEscapeCue14) {
            h.vars->bytes[2] = kVar2EscapeCliff;
            h.cursor->sub_step = kSubEscapeXa;
            h.area_change(h.user, static_cast<i32>(kAreaMountGlaus), TileCoord(kCliffWarpTileX),
                          TileCoord(kCliffWarpTileY), kCliffEntryFlags);
        }
        break;
    case kSubEscapeXa:
        h.cursor->timer = kEscapeDelayTicks;
        h.seq_stop(h.user, 0, 0);
        h.xa_start(h.user, 0, 1);
        h.cursor->sub_step = kSubEscapeDelay;
        [[fallthrough]];
    case kSubEscapeDelay: {
        const u16 prev = h.cursor->timer;
        h.cursor->timer = static_cast<u16>(prev - 1u);
        if (prev == 0u) {
            h.play_se(h.user, AreaSe(kSeEscapeLanding));
            WaitMessage(h, kMsgEscape, kSubEscapeFadeIn);
        }
        break;
    }
    case kSubEscapeFadeIn:
        if (h.game_request(h.user) != kRequestMessage) {
            h.set_ui_mode(h.user, kUiLongFadeIn);
            h.set_area_draw_flags(h.user, kAreaDrawAll);
            h.cursor->sub_step = kSubEscapeBgm;
        }
        break;
    case kSubEscapeBgm:
        if (h.window_busy(h.user) == 0u) {
            h.vars->bytes[0] = kVarRoofCue6;
            h.cursor->sub_step = kSubEscapeDone;
            h.rebuild_party(h.user);
            h.bgm_play(h.user, kBgmEscape, static_cast<i32>(kBgmCueLevel), static_cast<i32>(kBgmCueShape));
            h.set_game_flags(h.user, static_cast<u16>(h.game_flags(h.user) | kGameFlagEscape));
        }
        break;
    case kSubEscapeDone:
        if (h.vars->bytes[0] == kVarEscapeCue0B) {
            h.clear_script(h.user);
            h.vars->bytes[2] = kVar2EscapeEnd;
            h.vars->bytes[3] = 0u;
            h.cursor->sub_step = 0u;
            h.cursor->step = kStepPostEscape;
        }
        break;
    default:
        break;
    }
}

inline void StepNueBattle(Host& h) noexcept {
    switch (h.cursor->sub_step) {
    case kSubNueScroll:
        if (h.vars->bytes[0] == kVarNueCue1F) {
            h.start_scroll(h.user, 1);
            h.cursor->sub_step = kSubNueEncounter;
        }
        break;
    case kSubNueEncounter:
        if (h.vars->bytes[0] == kVarNueCue20) {
            h.battle_encounter(h.user, TileCoord(kNueTileX), TileCoord(kNueTileY), 2);
            h.start_scroll(h.user, 2);
            h.cursor->sub_step = kSubNueScripted;
        }
        break;
    case kSubNueScripted:
        if (h.vars->bytes[0] == kVarNueCue23) {
            h.cursor->sub_step = kSubNueClearFlag;
            h.battle_scripted(h.user, static_cast<i32>(kBattleNueMountGlaus));
        }
        break;
    case kSubNueClearFlag:
        if (h.vars->bytes[0] == kVarNueCue24) {
            h.cursor->sub_step = kSubNueSignal;
            h.set_game_flags(h.user, static_cast<u16>(h.game_flags(h.user) ^ kGameFlagEscape));
        }
        break;
    case kSubNueSignal:
        h.cursor->sub_step = kSubNueFinish;
        h.vars->bytes[0] = kVarNueCue40;
        break;
    case kSubNueFinish:
        if (h.vars->bytes[0] == kVarNueCue40) {
            h.vars->bytes[1] = 0u;
            h.vars->bytes[2] = 0u;
            ReturnToStart(h);
            h.cursor->timer = 0u;
            h.clear_script(h.user);
            h.set_flag(h.user, kFlagNueCleared);
        }
        break;
    default:
        break;
    }
}

inline void StepRooftopWait(Host& h, const RooftopOps& ops) noexcept {
    switch (h.cursor->sub_step) {
    case kSubRoofWaitFirst:
        if (++h.cursor->timer >= kRoofLongWaitTicks) {
            h.play_se(h.user, AreaSe(kSeRoofImpact));
            h.cursor->timer = 0u;
            h.vars->bytes[0] = kVarRoofCue8;
            h.cursor->sub_step = kSubRoofTurnBack;
        }
        break;
    case kSubRoofTurnBack:
        if (ops.camera_turn_x(h.user, kRoofCamTargetRight, 2) == 0) {
            h.cursor->sub_step = kSubRoofWaitSecond;
        }
        break;
    case kSubRoofWaitSecond:
        if (++h.cursor->timer >= kRoofShortWaitTicks) {
            h.cursor->timer = 0u;
            h.cursor->sub_step = kSubEscapeStart;
            h.vars->bytes[0] = kVarRoofCue15;
        }
        break;
    default:
        break;
    }
}

inline void StepRooftopOpening(Host& h, const RooftopOps& ops) noexcept {
    if (h.cursor->sub_step >= kSubRoofWaitFirst) {
        StepRooftopWait(h, ops);
        return;
    }
    switch (h.cursor->sub_step) {
    case 0u: {
        const i32 x = ops.lead_tile_x(h.user);
        const i32 y = ops.lead_tile_y(h.user);
        if ((x == kRoofTriggerMinX || x == kRoofTriggerMaxX) && y < kRoofTriggerMaxY) {
            h.set_script(h.user);
            h.cursor->timer = 0u;
            h.cursor->sub_step = 1u;
            h.vars->bytes[0] = 1u;
            h.vars->bytes[3] = 0u;
            ops.init_voice23(h.user);
            h.setup_party(h.user, kRoofPresetStart);
            h.start_scroll(h.user, 0);
            ops.set_scene_mode(h.user, 1u);
        }
        break;
    }
    case 1u:
        if (h.vars->bytes[0] == kVarRoofCue3 && ops.camera_turn_x(h.user, kRoofCamTargetLeft, -2) == 0) {
            h.cursor->sub_step = 2u;
        }
        break;
    case 2u:
        if (++h.cursor->timer >= kRoofShortWaitTicks) {
            h.vars->bytes[0] = kVarRoofCue5;
            h.cursor->timer = 0u;
            h.cursor->sub_step = kSubRoofWaitFirst;
            h.play_se(h.user, AreaSe(0u));
            ops.set_scene_mode(h.user, 2u);
        }
        break;
    default:
        break;
    }
}

inline void StepRooftopConfrontation(Host& h, const RooftopOps& ops) noexcept {
    if (h.cursor->sub_step <= kSubRoofWaitSecond) {
        StepRooftopOpening(h, ops);
    } else if (h.cursor->sub_step >= kSubNueScroll) {
        StepNueBattle(h);
    } else {
        StepEscapeSequence(h);
    }
}

} // namespace bof3::story::rooftop_confrontation
