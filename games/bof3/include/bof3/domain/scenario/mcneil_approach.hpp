#pragma once

#include <bof3/domain/scenario/runtime.hpp>

namespace bof3::domain::scenario::mcneil_approach {

inline constexpr u32 kMsgMcneil = 54u;

struct McneilOps {
    void (*step_camera_offset_z)(void* user, i16 delta, i16 reset_value, bool reset){};
    void (*seed_lead_actor)(void* user, i32 script_id){};
};

inline void finish_branch(Host& h, u32 flag_bit, bool clear_var0, bool clear_var3) noexcept {
    if (clear_var0) {
        h.vars->bytes[0] = 0u;
    }
    h.vars->bytes[1] = 0u;
    h.vars->bytes[2] = 0u;
    if (clear_var3) {
        h.vars->bytes[3] = 0u;
    }
    h.clear_script(h.user);
    return_to_start(h);
    h.set_flag(h.user, flag_bit);
}

inline void step_mcneil_opening(Host& h, const McneilOps& ops) noexcept {
    switch (h.cursor->sub_step) {
    case 0u:
        h.vars->bytes[2] = 1u;
        h.set_script(h.user);
        h.cursor->sub_step = 1u;
        h.area_change(h.user, static_cast<i32>(kAreaMcneil), tile_coord(0x15), tile_coord(0x13), kAreaEntryLoad);
        h.set_prev_selection(h.user, 1u);
        break;
    case 1u:
        h.set_area_draw_flags(h.user, kAreaDrawAll);
        ops.step_camera_offset_z(h.user, -0x80, 0, false);
        if (++h.vars->bytes[3] == 0x14u) {
            ops.step_camera_offset_z(h.user, 0, 0, true);
            h.vars->bytes[3] = 0u;
            h.vars->bytes[1] = 0u;
            h.cursor->sub_step = 2u;
        }
        break;
    case 2u:
        if (h.vars->bytes[0] == 6u) {
            h.start_scroll(h.user, 0);
            h.cursor->sub_step = 3u;
        }
        break;
    case 3u:
        if (h.vars->bytes[0] == 0x13u) {
            h.seq_stop(h.user, 0, 1);
            h.cursor->sub_step = 4u;
        }
        break;
    case 4u:
        if (h.vars->bytes[0] == 0x1Eu) {
            h.bgm_play(h.user, 0, static_cast<i32>(kBgmCueLevel), static_cast<i32>(kBgmCueShape));
            h.cursor->sub_step = 5u;
        }
        break;
    case 5u:
        if (h.vars->bytes[0] == 0x28u) {
            h.set_script(h.user);
            h.vars->bytes[0] = 0u;
            h.vars->bytes[2] = 2u;
            h.cursor->sub_step = 6u;
            h.set_flag(h.user, 0x3Au);
            h.area_change(h.user, static_cast<i32>(kAreaMcneil), tile_coord(0x15), tile_coord(0x13),
                          kAreaEntryLoad | kFacingUp);
        }
        break;
    case 6u:
        if (h.vars->bytes[0] == 4u) {
            finish_branch(h, 0x3Bu, false, true);
        }
        break;
    default:
        break;
    }
}

inline void step_confirm_branch(Host& h, bool clear_var0, bool clear_var3_on_19) noexcept {
    if ((h.message_flags(h.user) & kFrontendConfirm) == 0u) {
        return;
    }
    if (h.vars->bytes[3] == 0x14u) {
        finish_branch(h, 0x3Cu, clear_var0, true);
    } else if (h.vars->bytes[3] == 0x19u) {
        finish_branch(h, 0x3Du, clear_var0, clear_var3_on_19);
    }
}

inline void step_mcneil_dialogs(Host& h) noexcept {
    switch (h.cursor->sub_step) {
    case 13u:
    case 16u:
        if (h.game_request(h.user) != kRequestMessage) {
            wait_message(h, kMsgMcneil, static_cast<u8>(h.cursor->sub_step + 1u));
        }
        break;
    case 14u:
    case 17u:
        if (h.game_request(h.user) != kRequestMessage) {
            h.cursor->sub_step = static_cast<u8>(h.cursor->sub_step + 1u);
        }
        break;
    case 15u:
        step_confirm_branch(h, false, true);
        break;
    case 18u:
        step_confirm_branch(h, true, true);
        break;
    default:
        break;
    }
}

inline void step_mcneil_branches(Host& h, const McneilOps& ops) noexcept {
    if (h.cursor->sub_step >= 13u) {
        step_mcneil_dialogs(h);
        return;
    }
    switch (h.cursor->sub_step) {
    case 10u:
        if (h.vars->bytes[0] == 0x0Bu) {
            ops.seed_lead_actor(h.user, 0x92);
            h.cursor->sub_step = 11u;
            h.vars->bytes[0] = 0x0Cu;
            h.setup_party(h.user, 2);
        }
        break;
    case 11u:
        if (h.vars->bytes[0] == 0x0Du) {
            ops.seed_lead_actor(h.user, 0x93);
            h.cursor->sub_step = 12u;
            h.vars->bytes[0] = 0x0Eu;
        }
        break;
    case 12u:
        if (h.vars->bytes[3] == 0x14u) {
            finish_branch(h, 0x3Cu, false, true);
        } else if (h.vars->bytes[3] == 0x19u) {
            finish_branch(h, 0x3Du, false, true);
        }
        break;
    default:
        break;
    }
}

inline void step_mcneil(Host& h, const McneilOps& ops) noexcept {
    if (h.cursor->sub_step <= 6u) {
        step_mcneil_opening(h, ops);
    } else {
        step_mcneil_branches(h, ops);
    }
}

} // namespace bof3::domain::scenario::mcneil_approach
