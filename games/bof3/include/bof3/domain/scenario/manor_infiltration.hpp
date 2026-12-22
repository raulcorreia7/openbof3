#pragma once

#include <bof3/domain/scenario/manor_roof.hpp>
#include <bof3/domain/scenario/runtime.hpp>

namespace bof3::domain::scenario::manor_infiltration {

inline constexpr u32 kMsgCourtyardRetreat = 48u;
inline constexpr u32 kMsgGuardCapture = 22u;

inline void ClearManorAreaFlags(Host& h) noexcept {
    h.clear_flag(h.user, 0x24u);
    if (h.test_flag(h.user, 7u) == 0u) {
        return;
    }
    for (u32 bit : {0x2Bu, 0x2Cu, 0x3Eu}) {
        h.clear_flag(h.user, bit);
    }
    h.set_flag(h.user, 0x34u);
    for (u32 bit : {0x35u, 9u, 0x0Au, 0x0Bu}) {
        h.clear_flag(h.user, bit);
    }
}

inline void StepManorCutsceneLate(Host& h) noexcept {
    switch (h.cursor->sub_step) {
    case 5u:
        if (h.vars->bytes[0] == 1u) {
            h.vars->bytes[2] = 0u;
            h.clear_script(h.user);
            ReturnToStart(h);
        }
        break;
    case 10u:
        h.set_script(h.user);
        h.set_game_flags(h.user, static_cast<u16>(h.game_flags(h.user) | kFlagScrollLock));
        h.set_flag(h.user, 0x18u);
        h.setup_party(h.user, 0x11);
        h.cursor->sub_step = 0x0Bu;
        break;
    case 11u:
        if (h.vars->bytes[0] == 1u) {
            h.vars->bytes[2] = 4u;
            h.cursor->sub_step = 0x0Cu;
            h.area_change(h.user, static_cast<i32>(kAreaMcneilManor), TileCoord(0x5C), TileCoord(0x48), 0x93);
        }
        break;
    case 12u:
        if (h.vars->bytes[0] == 5u && (h.message_flags(h.user) & kFrontendConfirm) != 0u) {
            h.seq_fade_out(h.user, 0, 0, 4, 0x1E);
            h.rebuild_party(h.user);
            h.cursor->sub_step = 0u;
            h.set_game_flags(h.user, static_cast<u16>(h.game_flags(h.user) ^ kFlagScrollLock));
        }
        if (h.vars->bytes[0] == 6u) {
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
        if (h.vars->bytes[0] == 5u) {
            h.vars->bytes[0] = 0u;
            h.vars->bytes[2] = 2u;
            h.set_ui_mode(h.user, kUiLongFadeOut);
            h.cursor->sub_step = 1u;
        }
        if (h.vars->bytes[0] == 6u) {
            h.vars->bytes[0] = 0u;
            h.vars->bytes[1] = 0u;
            h.vars->bytes[2] = 0u;
            h.clear_script(h.user);
            ReturnToStart(h);
        }
        return;
    }
    if (h.cursor->sub_step == 4u) {
        i32 entry = 0x8D;
        if (h.party_size(h.user) == 3u) {
            entry = 0x8E;
        } else if (h.lead_char_id(h.user) == kCharRyuYoung) {
            entry = 0x8C;
        }
        h.cursor->sub_step = 5u;
        h.area_change(h.user, static_cast<i32>(kAreaMcneilManor), TileCoord(0x5E), TileCoord(0x49), entry);
        h.bgm_play(h.user, 0x21, static_cast<i32>(kBgmCueLevel), static_cast<i32>(kBgmCueShape));
    }
}

inline void StepManorCutscene(Host& h) noexcept {
    switch (h.cursor->sub_step) {
    case 0u:
    case 4u:
        StepManorCutsceneEntry(h);
        break;
    case 1u:
        if (h.window_busy(h.user) == 0u) {
            h.set_area_draw_flags(h.user, 0u);
            h.rebuild_party(h.user);
            h.cursor->sub_step = 2u;
            h.seq_fade_out(h.user, 0, 0, 4, 0x1E);
        }
        break;
    case 2u:
        h.xa_start(h.user, 0, 1);
        h.cursor->sub_step = 3u;
        break;
    case 3u:
        if (h.xa_idle(h.user) != 0u) {
            h.cursor->sub_step = 4u;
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
            if (h.vars->bytes[0] == 0xBEu) {
                h.cursor->sub_step = 2u;
            }
            if (h.vars->bytes[0] == 0xBFu) {
                h.cursor->sub_step = 5u;
            }
        }
        break;
    case 2u:
        h.vars->bytes[0] = 0u;
        h.cursor->sub_step = 3u;
        h.area_change(h.user, static_cast<i32>(kAreaMcneilManorArea), 0x110000, 0x3E0000, 0x88);
        h.set_prev_selection(h.user, 0x11u);
        h.set_game_flags(h.user, static_cast<u16>(h.game_flags(h.user) | 0x80u));
        break;
    case 3u:
        ClearManorAreaFlags(h);
        h.clear_script(h.user);
        ReturnToStart(h);
        break;
    case 5u:
        FinishScriptAndReset(h, true);
        h.vars->bytes[1] = h.test_flag(h.user, 0x3Au) == 0u ? 0u : 1u;
        break;
    default:
        break;
    }
}

inline void StepGuardCapture(Host& h) noexcept {
    switch (h.cursor->sub_step) {
    case 0u:
        h.vars->bytes[2] = 5u;
        h.setup_party(h.user, 6);
        h.cursor->sub_step = 1u;
        break;
    case 1u:
        if (h.vars->bytes[0] == 0x21u) {
            h.set_ui_mode(h.user, kUiLongFadeOut);
            h.cursor->sub_step = 2u;
        }
        break;
    case 2u:
        if (h.window_busy(h.user) == 0u) {
            h.set_area_draw_flags(h.user, 0u);
            WaitMessage(h, kMsgGuardCapture, 3u);
        }
        break;
    case 3u:
        if (h.game_request(h.user) != kRequestMessage) {
            h.vars->bytes[2] = 0u;
            h.vars->bytes[0] = 0u;
            h.cursor->sub_step = 4u;
            h.area_change(h.user, static_cast<i32>(kAreaMcneilManorArea), TileCoord(38), TileCoord(25),
                          kAreaEntryLoad | kFacingDownLeft);
            h.set_prev_selection(h.user, 0x11u);
            h.set_game_flags(h.user, static_cast<u16>(h.game_flags(h.user) | 0x80u));
        }
        break;
    case 4u:
        h.clear_script(h.user);
        ReturnToStart(h);
        ClearManorAreaFlags(h);
        break;
    default:
        break;
    }
}

} // namespace bof3::domain::scenario::manor_infiltration
