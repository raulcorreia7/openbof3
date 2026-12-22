#pragma once

#include <bof3/domain/scenario/runtime.hpp>

namespace bof3::domain::scenario::parch_shisu {

inline constexpr u32 kMsgParchOutro = 64u;

struct ParchOps {
    void (*lose_ryu_adult_hp)(void* user, u16 amount){};
};

inline void step_parch_intro_fade(Host& h) noexcept {
    switch (h.cursor->sub_step) {
    case 10u:
        h.set_script(h.user);
        if (h.game_request(h.user) != kRequestMessage) {
            h.set_ui_mode(h.user, kUiLongFadeOut);
            h.seq_fade_out(h.user, 0, 0, 4, 0x1E);
            h.cursor->sub_step = 11u;
        }
        break;
    case 11u:
        if (h.window_busy(h.user) == 0u) {
            h.set_game_request(h.user, kRequestShisu);
            h.set_area_draw_flags(h.user, 0u);
            h.seq_play(h.user, 0, 1, static_cast<i32>(kBgmCueLevel), static_cast<i32>(kBgmCueLevel));
        }
        break;
    case 12u:
        if (h.game_request(h.user) == kRequestIdle) {
            h.cursor->sub_step = 13u;
            h.vars->bytes[0] = 0u;
            h.area_change(h.user, static_cast<i32>(kAreaParch), 0x290000, 0x540000, kAreaEntryLoad | kFacingUpRight);
        }
        break;
    default:
        break;
    }
}

inline void step_parch_intro(Host& h) noexcept {
    if (h.cursor->sub_step >= 10u && h.cursor->sub_step <= 12u) {
        step_parch_intro_fade(h);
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
        if (h.vars->bytes[0] == 7u && h.game_request(h.user) != kRequestMessage) {
            h.set_game_request(h.user, kRequestShisu);
            h.set_area_draw_flags(h.user, 0u);
        }
        break;
    case 5u:
        if (h.game_request(h.user) == kRequestIdle) {
            h.cursor->sub_step = 6u;
            h.vars->bytes[0] = 0u;
            h.set_flag(h.user, 0x0Au);
            h.area_change(h.user, static_cast<i32>(kAreaParch), 0x290000, 0x540000, kAreaEntryLoad | kFacingUpRight);
        }
        break;
    case 6u:
    case 13u:
        h.set_area_draw_flags(h.user, kAreaDrawAll);
        h.cursor->sub_step = static_cast<u8>(h.cursor->sub_step + 1u);
        break;
    case 7u:
    case 14u:
        if (h.vars->bytes[0] == 3u) {
            finish_script_and_reset(h, false);
        }
        break;
    default:
        break;
    }
}

inline void step_parch_fail_branch(Host& h, const ParchOps& ops) noexcept {
    switch (h.cursor->sub_step) {
    case 30u:
        h.set_area_draw_flags(h.user, kAreaDrawAll);
        h.cursor->sub_step = 31u;
        break;
    case 31u:
        if (h.vars->bytes[0] == 1u) {
            h.xa_start(h.user, 7, 1);
            h.cursor->sub_step = 32u;
        }
        break;
    case 32u:
        if (h.xa_idle(h.user) != 0u) {
            h.cursor->sub_step = 33u;
        }
        break;
    case 33u:
        if (h.vars->bytes[0] == 4u) {
            h.xa_start(h.user, 6, 1);
            h.cursor->sub_step = 34u;
        }
        break;
    case 34u:
        if (h.xa_idle(h.user) != 0u) {
            h.vars->bytes[0] = 5u;
            h.cursor->sub_step = 35u;
        }
        break;
    case 35u:
        if (h.vars->bytes[0] == 6u) {
            ops.lose_ryu_adult_hp(h.user, 0xFFFFu);
            finish_script_and_reset(h, false);
        }
        break;
    default:
        break;
    }
}

inline void step_parch_success_outro(Host& h) noexcept {
    switch (h.cursor->sub_step) {
    case 45u:
        if (h.game_request(h.user) != kRequestMessage) {
            h.cursor->sub_step = 46u;
            h.vars->bytes[2] = 1u;
            h.set_flag(h.user, 0x0Bu);
            h.area_change(h.user, static_cast<i32>(kAreaParch), 0x290000, 0x530000, kAreaEntryLoad | kFacingDown);
            h.bgm_play(h.user, 0x83, static_cast<i32>(kBgmCueLevel), static_cast<i32>(kBgmCueShape));
        }
        break;
    case 46u:
        if (h.vars->bytes[0] == 4u) {
            h.bgm_pause(h.user, 0x83);
            h.xa_start(h.user, 2, 1);
            h.cursor->sub_step = 47u;
        }
        break;
    case 47u:
        if (h.xa_idle(h.user) != 0u) {
            h.bgm_resume(h.user, 0x83);
            h.cursor->sub_step = 48u;
        }
        break;
    case 48u:
        if (h.vars->bytes[0] == 0x0Au) {
            h.set_flag(h.user, 0x0Cu);
            finish_script_and_reset(h, false);
        }
        break;
    default:
        break;
    }
}

inline void step_parch_success_branch(Host& h) noexcept {
    if (h.cursor->sub_step >= 45u) {
        step_parch_success_outro(h);
        return;
    }
    switch (h.cursor->sub_step) {
    case 40u:
        h.set_area_draw_flags(h.user, kAreaDrawAll);
        h.cursor->sub_step = 41u;
        break;
    case 41u:
        if (h.vars->bytes[0] == 5u) {
            h.seq_play(h.user, 0, 1, static_cast<i32>(kBgmCueLevel), static_cast<i32>(kBgmCueLevel));
            h.cursor->sub_step = 42u;
        }
        break;
    case 42u:
        if (h.vars->bytes[0] == 0x0Au) {
            h.seq_fade_out(h.user, 0, 1, 4, 0x1E);
            h.vars->bytes[0] = 0u;
            h.cursor->sub_step = 43u;
            h.set_ui_mode(h.user, kUiLongFadeOut);
        }
        break;
    case 43u:
        if (h.window_busy(h.user) == 0u) {
            h.set_area_draw_flags(h.user, 0u);
            h.cursor->sub_step = 44u;
        }
        break;
    case 44u:
        wait_message(h, kMsgParchOutro, 45u);
        break;
    default:
        break;
    }
}

inline void step_parch_shisu(Host& h, const ParchOps& ops) noexcept {
    if (h.cursor->sub_step == 20u) {
        if (h.game_request(h.user) != kRequestIdle) {
            return;
        }
        h.vars->bytes[0] = 0u;
        h.set_flag(h.user, 0x0Au);
        if (h.vars->bytes[3] == 1u) {
            h.cursor->sub_step = 30u;
            h.area_change(h.user, static_cast<i32>(kAreaParch), 0x290000, 0x540000, kAreaEntryLoad | kFacingRight);
            h.set_prev_selection(h.user, kSlotNone);
        } else {
            h.cursor->sub_step = 40u;
            h.area_change(h.user, static_cast<i32>(kAreaParch), 0x290000, 0x540000, kAreaEntryLoad | kFacingDownRight);
        }
        return;
    }
    if (h.cursor->sub_step < 20u) {
        step_parch_intro(h);
    } else if (h.cursor->sub_step < 40u) {
        step_parch_fail_branch(h, ops);
    } else {
        step_parch_success_branch(h);
    }
}

} // namespace bof3::domain::scenario::parch_shisu
