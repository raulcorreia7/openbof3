#pragma once

#include <bof3/domain/scenario/runtime.hpp>

namespace bof3::domain::scenario::arena_entry {

inline constexpr u32 kMsgSwapAlt = 31u;
inline constexpr u32 kMsgSwapMain = 32u;
inline constexpr u32 kMsgPromptAlt = 35u;
inline constexpr u32 kMsgPromptMain = 36u;
inline constexpr u32 kMsgPromptFollow = 37u;

inline void step_prompt_arena_entry(Host& h) noexcept {
    switch (h.cursor->sub_step) {
    case 0u: {
        if ((h.message_flags(h.user) & kFrontendConfirm) == 0u) {
            break;
        }
        const u8 idx = static_cast<u8>(h.emi_char_index(h.user) & kEmiIndexMask);
        if (idx == 1u) {
            h.start_message(h.user, kMsgPromptAlt);
        } else if (idx == 2u) {
            h.start_message(h.user, kMsgPromptMain);
        } else {
            return;
        }
        h.set_game_request(h.user, kRequestMessage);
        h.cursor->sub_step = 1u;
        break;
    }
    case 1u:
        if (h.vars->bytes[0] == 2u) {
            if (h.game_request(h.user) != kRequestMessage) {
                h.cursor->sub_step = 2u;
            }
            break;
        }
        if (h.vars->bytes[0] == 0x0Au) {
            h.cursor->sub_step = 4u;
        }
        break;
    case 2u:
        wait_message(h, kMsgPromptFollow, 3u);
        break;
    case 3u:
        if (h.game_request(h.user) != kRequestMessage) {
            finish_script_and_reset(h, true);
        }
        break;
    case 4u:
        if (h.vars->bytes[0] == 0x14u) {
            h.set_flag(h.user, 0x1Au);
            finish_script_and_reset(h, true);
        }
        break;
    default:
        break;
    }
}

inline void swap_arena_confirm_branch(Host& h, u8 target_step) noexcept {
    if (h.game_request(h.user) == kRequestMessage) {
        return;
    }
    if (h.vars->bytes[0] == 0x2Bu) {
        h.vars->bytes[0] = 0x2Du;
        h.cursor->sub_step = 4u;
    } else if (h.vars->bytes[0] == 0x2Cu) {
        h.vars->bytes[0] = 0x32u;
        h.cursor->sub_step = target_step;
    }
}

inline void swap_arena_commit(Host& h, u8 var2, u32 set_bit, u32 clear_bit) noexcept {
    if (h.vars->bytes[0] != 0x33u || h.game_request(h.user) == kRequestMessage) {
        return;
    }
    h.vars->bytes[2] = var2;
    h.cursor->sub_step = 6u;
    h.set_flag(h.user, set_bit);
    h.clear_flag(h.user, clear_bit);
    h.area_change(h.user, static_cast<i32>(kAreaContestOuter), 0x270000, 0xAD0000, kFacingRight);
}

inline void step_swap_arena_alt(Host& h) noexcept {
    switch (h.cursor->sub_step) {
    case 15u:
        if ((h.message_flags(h.user) & kFrontendConfirm) != 0u) {
            wait_message(h, kMsgSwapAlt, 17u);
        }
        break;
    case 17u:
        swap_arena_confirm_branch(h, 18u);
        break;
    case 18u:
        swap_arena_commit(h, 5u, 0x16u, 0x17u);
        break;
    default:
        break;
    }
}

inline void step_swap_arena_select(Host& h) noexcept {
    if ((h.message_flags(h.user) & kFrontendConfirm) == 0u) {
        return;
    }
    const u8 idx = static_cast<u8>(h.emi_char_index(h.user) & kEmiIndexMask);
    if (idx == 1u) {
        h.cursor->sub_step = 15u;
    } else if (idx == 2u) {
        h.cursor->sub_step = 1u;
    }
}

inline void step_swap_arena_main_finish(Host& h) noexcept {
    if (h.cursor->sub_step == 4u) {
        if (h.vars->bytes[0] == 0x2Eu && h.game_request(h.user) != kRequestMessage) {
            finish_script_and_reset(h, true);
        }
    } else if (h.cursor->sub_step == 5u) {
        swap_arena_commit(h, 6u, 0x17u, 0x16u);
    } else if (h.cursor->sub_step == 6u && h.vars->bytes[0] == 2u) {
        h.vars->clear_except_choice();
        h.clear_script(h.user);
        return_to_start(h);
    }
}

inline void step_swap_arena_partner(Host& h) noexcept {
    if (h.cursor->sub_step >= 15u) {
        step_swap_arena_alt(h);
        return;
    }
    switch (h.cursor->sub_step) {
    case 0u:
        step_swap_arena_select(h);
        break;
    case 1u:
        if ((h.message_flags(h.user) & kFrontendConfirm) != 0u) {
            wait_message(h, kMsgSwapMain, 2u);
        }
        break;
    case 2u:
        if (h.game_request(h.user) != kRequestMessage) {
            h.cursor->sub_step = 3u;
        }
        break;
    case 3u:
        swap_arena_confirm_branch(h, 5u);
        break;
    case 4u:
    case 5u:
    case 6u:
        step_swap_arena_main_finish(h);
        break;
    default:
        break;
    }
}

} // namespace bof3::domain::scenario::arena_entry
