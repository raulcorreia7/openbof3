#pragma once

#include <bof3/domain/scenario/runtime.hpp>

namespace bof3::domain::scenario::garr_match {

inline constexpr u32 kMsgGarrPrompt = 132u;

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
        if (h.vars->bytes[0] == 3u) {
            h.vars->bytes[0] = 0u;
            h.cursor->sub_step = 3u;
            h.set_flag(h.user, 0x2Du);
            h.area_change(h.user, static_cast<i32>(kAreaContestGarrFight), TileCoord(32), TileCoord(10),
                          kAreaEntryLoad | kAreaEntryAlt | kFacingDownLeft);
            h.set_prev_selection(h.user, 0x4Fu);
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
    case 3u:
        if (h.vars->bytes[0] == 7u) {
            h.cursor->sub_step = 4u;
            h.set_flag(h.user, 0x2Eu);
            h.set_game_flags(h.user, static_cast<u16>(h.game_flags(h.user) | kFlagScrollLock));
            h.play_se(h.user, AreaSe(8u));
            const u8 idx = static_cast<u8>(h.emi_char_index(h.user) & kEmiIndexMask);
            if (idx == 1u || idx == 2u) {
                const i32 entry = kAreaEntryLoad | (idx == 1u ? kFacingDown : kFacingDownRight);
                h.area_change(h.user, static_cast<i32>(kAreaContestGarrFight), TileCoord(129), TileCoord(7), entry);
                h.set_prev_selection(h.user, kSlotNone);
            }
        }
        break;
    case 4u:
        if (h.vars->bytes[0] == 2u) {
            h.set_ui_mode(h.user, kUiLongFadeOut);
            h.cursor->sub_step = 5u;
        }
        break;
    case 5u:
        if (h.window_busy(h.user) == 0u) {
            h.set_area_draw_flags(h.user, 0u);
            h.cursor->sub_step = 6u;
        }
        break;
    default:
        break;
    }
}

inline void StepGarrMid(Host& h, const GarrOps& ops) noexcept {
    switch (h.cursor->sub_step) {
    case 6u: {
        const u8 idx = static_cast<u8>(h.emi_char_index(h.user) & kEmiIndexMask);
        if (idx == 1u) {
            h.scenario_dispatch(h.user, 0);
        } else if (idx == 2u) {
            h.scenario_dispatch(h.user, 1);
            h.scenario_dispatch(h.user, 3);
        }
        h.vars->bytes[2] = 1u;
        h.cursor->sub_step = 7u;
        h.area_change(h.user, static_cast<i32>(kAreaContestGarrFight), TileCoord(198), TileCoord(15) + kCoordHalf,
                      kAreaEntryLoad | kFacingUpRight);
        h.set_prev_selection(h.user, kSlotNone);
        break;
    }
    case 7u:
        h.set_area_draw_flags(h.user, kAreaDrawAll);
        h.cursor->sub_step = 8u;
        break;
    case 8u:
        if (h.vars->bytes[0] == 1u) {
            h.start_scroll(h.user, 0);
            h.cursor->sub_step = 9u;
        }
        break;
    case 9u:
        if (h.vars->bytes[0] == 7u) {
            h.play_se(h.user, AreaSe(9u));
            h.bgm_play(h.user, 0x66, static_cast<i32>(kBgmCueLevel), static_cast<i32>(kBgmCueShape));
            h.cursor->sub_step = 10u;
        }
        break;
    case 10u:
        if (h.vars->bytes[0] == 0x0Bu) {
            h.battle_encounter(h.user, ops.lead_pos_x(h.user), ops.lead_pos_y(h.user), 0x16);
            h.battle_scripted(h.user, static_cast<i32>(kBattleContestGarr));
            h.cursor->sub_step = 11u;
        }
        break;
    default:
        break;
    }
}

inline void StepGarrLate(Host& h) noexcept {
    switch (h.cursor->sub_step) {
    case 11u:
        if (h.vars->bytes[0] == 0x0Cu) {
            h.setup_party(h.user, 3);
            h.bgm_play(h.user, 0x6A, static_cast<i32>(kBgmCueLevel), 0x10);
            h.cursor->sub_step = 12u;
        }
        break;
    case 12u:
        if (h.vars->bytes[0] == 0x14u) {
            h.cursor->sub_step = 13u;
            h.set_flag(h.user, 0x2Fu);
            h.set_ui_mode(h.user, kUiLongFadeOut);
        }
        break;
    case 13u:
        if (h.window_busy(h.user) == 0u) {
            h.set_area_draw_flags(h.user, 0u);
            h.cursor->sub_step = 14u;
        }
        break;
    case 14u: {
        const u8 idx = static_cast<u8>(h.emi_char_index(h.user) & kEmiIndexMask);
        if (idx == 1u || idx == 2u) {
            h.cursor->sub_step = 15u;
            h.run_scenario(h.user, 1);
            h.run_scenario(h.user, idx == 1u ? 2 : 3);
            const i32 entry = idx == 1u ? (kAreaEntryLoad | kFacingUp) : kAreaEntryLoad;
            h.area_change(h.user, static_cast<i32>(kAreaContestGarrFight), TileCoord(129), TileCoord(11), entry);
        }
        break;
    }
    case 15u:
        h.set_area_draw_flags(h.user, kAreaDrawAll);
        h.cursor->sub_step = 16u;
        break;
    case 16u:
        if (h.vars->bytes[0] == 8u) {
            h.rebuild_party(h.user);
            h.set_game_flags(h.user, static_cast<u16>(h.game_flags(h.user) ^ kFlagScrollLock));
            h.set_flag(h.user, 0x3Du);
            h.clear_script(h.user);
            ReturnToStart(h);
        }
        break;
    default:
        break;
    }
}

inline void StepGarrMatch(Host& h, const GarrOps& ops) noexcept {
    if (h.cursor->sub_step <= 5u) {
        StepGarrEarly(h);
    } else if (h.cursor->sub_step <= 10u) {
        StepGarrMid(h, ops);
    } else {
        StepGarrLate(h);
    }
}

inline void ShowGarrPrompt(Host& h) noexcept {
    ShowWarningStep(h, kMsgGarrPrompt, 0);
}

} // namespace bof3::domain::scenario::garr_match
