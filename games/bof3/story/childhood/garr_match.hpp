#pragma once

// [bof3:arena.garr] Source: SCENA05 / BOSS022 (emi/scenario/scena05/00 :: Boss022_ContestGarr)
#include <bof3/systems/core/runtime.hpp>

namespace bof3::story::garr_match {

inline constexpr u32 kMsgGarrPrompt = 132u;

inline constexpr u8 kSubGarrEnter = 3u;
inline constexpr u8 kSubGarrFadeOut = 4u;
inline constexpr u8 kSubGarrWaitFade = 5u;
inline constexpr u8 kSubGarrArenaWarp = 6u;
inline constexpr u8 kSubGarrShowArena = 7u;
inline constexpr u8 kSubGarrScroll = 8u;
inline constexpr u8 kSubGarrMusic = 9u;
inline constexpr u8 kSubGarrBattle = 10u;
inline constexpr u8 kSubGarrPostBattle = 11u;
inline constexpr u8 kSubGarrOutroFade = 12u;
inline constexpr u8 kSubGarrOutroBlackout = 13u;
inline constexpr u8 kSubGarrOutroWarp = 14u;
inline constexpr u8 kSubGarrOutroShow = 15u;
inline constexpr u8 kSubGarrOutroFinish = 16u;

inline constexpr u8 kVarGarrCue3 = 3u;
inline constexpr u8 kVarGarrCue7 = 7u;
inline constexpr u8 kVarGarrCue8 = 8u;
inline constexpr u8 kVarGarrCue11 = 0x0Bu;
inline constexpr u8 kVarGarrCue12 = 0x0Cu;
inline constexpr u8 kVarGarrCue20 = 0x14u;

inline constexpr u32 kFlagGarrIntro = 0x2Du;
inline constexpr u32 kFlagGarrEnter = 0x2Eu;
inline constexpr u32 kFlagGarrDefeated = 0x2Fu;
inline constexpr u32 kFlagGarrCleared = 0x3Du;
inline constexpr u8 kPrevGarrEnter = 0x4Fu;
inline constexpr u32 kSeGarrCue = 8u;
inline constexpr u32 kSeGarrBattle = 9u;
inline constexpr i32 kBgmGarrBattle = 0x66;
inline constexpr i32 kBgmGarrOutro = 0x6A;
inline constexpr i32 kBgmGarrOutroShape = 0x10;
inline constexpr i32 kEncounterGarr = 0x16;
inline constexpr i32 kPartyPresetGarrPost = 3;
inline constexpr i32 kScenarioGarrAlt = 3;

inline constexpr i32 kGarrIntroTileX = 32;
inline constexpr i32 kGarrIntroTileY = 10;
inline constexpr i32 kGarrHallTileX = 129;
inline constexpr i32 kGarrHallTileY = 7;
inline constexpr i32 kGarrArenaTileX = 198;
inline constexpr i32 kGarrArenaTileY = 15;
inline constexpr i32 kGarrOutroTileY = 11;

struct GarrOps {
    i32 (*lead_pos_x)(void* user){};
    i32 (*lead_pos_y)(void* user){};
};

inline void StepGarrEarlyConfirm(Host& h) noexcept {
    switch (h.cursor->sub_step) {
    case 0u:
        if ((h.message_flags(h.user) & kFrontendConfirm) == 0u) {
            break;
        }
        if (h.vars->bytes[0] == 1u) {
            h.cursor->sub_step = 1u;
        } else {
            h.clear_script(h.user);
            h.vars->bytes[0] = 0u;
            ReturnToStart(h);
        }
        break;
    case 1u:
        h.vars->bytes[0] = 2u;
        h.cursor->sub_step = 2u;
        break;
    case 2u:
        if (h.vars->bytes[0] == kVarGarrCue3) {
            h.vars->bytes[0] = 0u;
            h.cursor->sub_step = kSubGarrEnter;
            h.set_flag(h.user, kFlagGarrIntro);
            h.area_change(h.user, static_cast<i32>(kAreaContestGarrFight), TileCoord(kGarrIntroTileX),
                          TileCoord(kGarrIntroTileY), kAreaEntryLoad | kAreaEntryAlt | kFacingDownLeft);
            h.set_prev_selection(h.user, kPrevGarrEnter);
        }
        break;
    default:
        break;
    }
}

inline void StepGarrEarly(Host& h) noexcept {
    if (h.cursor->sub_step <= 2u) {
        StepGarrEarlyConfirm(h);
        return;
    }
    switch (h.cursor->sub_step) {
    case kSubGarrEnter:
        if (h.vars->bytes[0] == kVarGarrCue7) {
            h.cursor->sub_step = kSubGarrFadeOut;
            h.set_flag(h.user, kFlagGarrEnter);
            h.set_game_flags(h.user, static_cast<u16>(h.game_flags(h.user) | kFlagScrollLock));
            h.play_se(h.user, AreaSe(kSeGarrCue));
            const u8 idx = static_cast<u8>(h.emi_char_index(h.user) & kEmiIndexMask);
            if (idx == 1u || idx == 2u) {
                const i32 entry = kAreaEntryLoad | (idx == 1u ? kFacingDown : kFacingDownRight);
                h.area_change(h.user, static_cast<i32>(kAreaContestGarrFight), TileCoord(kGarrHallTileX),
                              TileCoord(kGarrHallTileY), entry);
                h.set_prev_selection(h.user, kSlotNone);
            }
        }
        break;
    case kSubGarrFadeOut:
        if (h.vars->bytes[0] == 2u) {
            h.set_ui_mode(h.user, kUiLongFadeOut);
            h.cursor->sub_step = kSubGarrWaitFade;
        }
        break;
    case kSubGarrWaitFade:
        if (h.window_busy(h.user) == 0u) {
            h.set_area_draw_flags(h.user, 0u);
            h.cursor->sub_step = kSubGarrArenaWarp;
        }
        break;
    default:
        break;
    }
}

inline void StepGarrMid(Host& h, const GarrOps& ops) noexcept {
    switch (h.cursor->sub_step) {
    case kSubGarrArenaWarp: {
        const u8 idx = static_cast<u8>(h.emi_char_index(h.user) & kEmiIndexMask);
        if (idx == 1u) {
            h.scenario_dispatch(h.user, 0);
        } else if (idx == 2u) {
            h.scenario_dispatch(h.user, 1);
            h.scenario_dispatch(h.user, kScenarioGarrAlt);
        }
        h.vars->bytes[2] = 1u;
        h.cursor->sub_step = kSubGarrShowArena;
        h.area_change(h.user, static_cast<i32>(kAreaContestGarrFight), TileCoord(kGarrArenaTileX),
                      TileCoord(kGarrArenaTileY) + kCoordHalf, kAreaEntryLoad | kFacingUpRight);
        h.set_prev_selection(h.user, kSlotNone);
        break;
    }
    case kSubGarrShowArena:
        h.set_area_draw_flags(h.user, kAreaDrawAll);
        h.cursor->sub_step = kSubGarrScroll;
        break;
    case kSubGarrScroll:
        if (h.vars->bytes[0] == 1u) {
            h.start_scroll(h.user, 0);
            h.cursor->sub_step = kSubGarrMusic;
        }
        break;
    case kSubGarrMusic:
        if (h.vars->bytes[0] == kVarGarrCue7) {
            h.play_se(h.user, AreaSe(kSeGarrBattle));
            h.bgm_play(h.user, kBgmGarrBattle, static_cast<i32>(kBgmCueLevel), static_cast<i32>(kBgmCueShape));
            h.cursor->sub_step = kSubGarrBattle;
        }
        break;
    case kSubGarrBattle:
        if (h.vars->bytes[0] == kVarGarrCue11) {
            h.battle_encounter(h.user, ops.lead_pos_x(h.user), ops.lead_pos_y(h.user), kEncounterGarr);
            h.battle_scripted(h.user, static_cast<i32>(kBattleContestGarr));
            h.cursor->sub_step = kSubGarrPostBattle;
        }
        break;
    default:
        break;
    }
}

inline void StepGarrLate(Host& h) noexcept {
    switch (h.cursor->sub_step) {
    case kSubGarrPostBattle:
        if (h.vars->bytes[0] == kVarGarrCue12) {
            h.setup_party(h.user, kPartyPresetGarrPost);
            h.bgm_play(h.user, kBgmGarrOutro, static_cast<i32>(kBgmCueLevel), kBgmGarrOutroShape);
            h.cursor->sub_step = kSubGarrOutroFade;
        }
        break;
    case kSubGarrOutroFade:
        if (h.vars->bytes[0] == kVarGarrCue20) {
            h.cursor->sub_step = kSubGarrOutroBlackout;
            h.set_flag(h.user, kFlagGarrDefeated);
            h.set_ui_mode(h.user, kUiLongFadeOut);
        }
        break;
    case kSubGarrOutroBlackout:
        if (h.window_busy(h.user) == 0u) {
            h.set_area_draw_flags(h.user, 0u);
            h.cursor->sub_step = kSubGarrOutroWarp;
        }
        break;
    case kSubGarrOutroWarp: {
        const u8 idx = static_cast<u8>(h.emi_char_index(h.user) & kEmiIndexMask);
        if (idx == 1u || idx == 2u) {
            h.cursor->sub_step = kSubGarrOutroShow;
            h.run_scenario(h.user, 1);
            h.run_scenario(h.user, idx == 1u ? 2 : kScenarioGarrAlt);
            const i32 entry = idx == 1u ? (kAreaEntryLoad | kFacingUp) : kAreaEntryLoad;
            h.area_change(h.user, static_cast<i32>(kAreaContestGarrFight), TileCoord(kGarrHallTileX),
                          TileCoord(kGarrOutroTileY), entry);
        }
        break;
    }
    case kSubGarrOutroShow:
        h.set_area_draw_flags(h.user, kAreaDrawAll);
        h.cursor->sub_step = kSubGarrOutroFinish;
        break;
    case kSubGarrOutroFinish:
        if (h.vars->bytes[0] == kVarGarrCue8) {
            h.rebuild_party(h.user);
            h.set_game_flags(h.user, static_cast<u16>(h.game_flags(h.user) ^ kFlagScrollLock));
            h.set_flag(h.user, kFlagGarrCleared);
            h.clear_script(h.user);
            ReturnToStart(h);
        }
        break;
    default:
        break;
    }
}

inline void StepGarrMatch(Host& h, const GarrOps& ops) noexcept {
    if (h.cursor->sub_step <= kSubGarrWaitFade) {
        StepGarrEarly(h);
    } else if (h.cursor->sub_step <= kSubGarrBattle) {
        StepGarrMid(h, ops);
    } else {
        StepGarrLate(h);
    }
}

inline void ShowGarrPrompt(Host& h) noexcept {
    ShowWarningStep(h, kMsgGarrPrompt, 0);
}

} // namespace bof3::story::garr_match
