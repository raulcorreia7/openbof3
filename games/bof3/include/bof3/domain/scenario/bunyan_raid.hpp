#pragma once

#include <bof3/domain/scenario/runtime.hpp>

namespace bof3::domain::scenario::bunyan_raid {

struct RaidOps {
    u8 (*chest_flag_4)(void* user){};
    void (*clear_rei_joined)(void* user){};
    void (*spawn_typed)(void* user, u8 type){};
    void (*set_member_flag)(void* user, usize member, u8 mask){};
    void (*clear_member_flag)(void* user, usize member, u8 mask){};
    u16 (*pad_pressed)(void* user){};
    void (*select_script)(void* user, i32 script_id){};
    u16 (*member0_script_pc)(void* user){};
    u8 (*member0_anim_delay)(void* user){};
    u8 (*camera_moving)(void* user){};
};

inline void spawn_raid_pair(Host& h, const RaidOps& ops) noexcept {
    h.bgm_play(h.user, 9, static_cast<i32>(kBgmCueLevel), static_cast<i32>(kBgmCueShape));
    ops.spawn_typed(h.user, 0x15u);
    ops.spawn_typed(h.user, 0x55u);
}

inline void step_raid_fade_in(Host& h) noexcept {
    switch (h.cursor->sub_step) {
    case 10u:
        if (h.vars->bytes[0] == 2u) {
            h.bgm_play(h.user, 10, static_cast<i32>(kBgmCueLevel), static_cast<i32>(kBgmCueShape));
            h.set_area_draw_flags(h.user, 0u);
            h.start_scroll(h.user, 1);
            h.cursor->sub_step = 11u;
        }
        break;
    case 11u:
        if (h.vars->bytes[0] == 3u) {
            h.set_area_draw_flags(h.user, kAreaDrawAll);
            h.cursor->sub_step = 12u;
        }
        break;
    case 12u:
        if (h.vars->bytes[0] == 0x1Au) {
            h.cursor->sub_step = 15u;
            h.set_ui_mode(h.user, kUiSlowFadeOut);
        }
        break;
    default:
        break;
    }
}

inline void step_raid_early(Host& h, const RaidOps& ops) noexcept {
    if (h.cursor->sub_step >= 10u) {
        step_raid_fade_in(h);
        return;
    }
    switch (h.cursor->sub_step) {
    case 0u:
        if (h.message_request(h.user) == 2u && (h.message_flags(h.user) & kFrontendConfirm) != 0u &&
            ops.chest_flag_4(h.user) != 0u) {
            h.set_script(h.user);
            h.vars->bytes[0] = 5u;
            h.cursor->sub_step = 1u;
            h.cursor->step = 6;
        }
        break;
    case 1u:
        h.set_flag(h.user, 6u);
        h.cursor->sub_step = 2u;
        h.setup_party(h.user, 2);
        h.vars->bytes[3] = 0u;
        break;
    case 2u:
        if (h.vars->bytes[0] == 0x0Cu) {
            h.seq_stop(h.user, 0, 1);
            h.cursor->sub_step = 3u;
        }
        break;
    case 3u:
        if (h.vars->bytes[0] == 0x23u) {
            return_to_start(h);
            h.vars->bytes[1] = 3u;
            h.vars->bytes[2] = 3u;
            h.vars->bytes[0] = 0u;
            h.clear_script(h.user);
        }
        break;
    default:
        break;
    }
}

inline void step_raid_action(Host& h, const RaidOps& ops) noexcept {
    switch (h.cursor->sub_step) {
    case 18u:
        if ((h.vars->bytes[3] & 0x80u) != 0u) {
            h.cursor->sub_step = 20u;
            ops.clear_member_flag(h.user, 0u, 0x40u);
        } else if (h.vars->bytes[1] != 2u && ops.pad_pressed(h.user) == kPadRUp) {
            ops.set_member_flag(h.user, 0u, 0x40u);
            h.play_se(h.user, area_se(15u));
            ops.select_script(h.user, 0x44);
            h.vars->bytes[1] = 1u;
            h.cursor->sub_step = 19u;
        }
        break;
    case 19u:
        if (ops.member0_script_pc(h.user) == 0x0Cu && ops.member0_anim_delay(h.user) == 1u) {
            ops.select_script(h.user, 5);
            h.cursor->sub_step = 18u;
        }
        break;
    case 20u:
        if ((h.vars->bytes[2] & 0x80u) != 0u) {
            h.vars->bytes[0] = 6u;
            h.cursor->sub_step = 25u;
        } else {
            h.vars->bytes[0] = 7u;
            h.cursor->sub_step = 21u;
        }
        break;
    case 21u:
        if (h.vars->bytes[0] == 0x1Eu) {
            h.vars->bytes[0] = 0x1Fu;
            h.vars->clear_except_choice();
            h.cursor->timer = 0u;
            spawn_raid_pair(h, ops);
            ops.set_member_flag(h.user, 0u, 0x40u);
            ops.set_member_flag(h.user, 1u, 0x40u);
            h.setup_party(h.user, 5);
            h.cursor->sub_step = 18u;
        }
        break;
    default:
        break;
    }
}

inline void step_bunyan_raid(Host& h, const RaidOps& ops) noexcept {
    switch (h.cursor->sub_step) {
    case 15u:
        if (h.window_busy(h.user) == 0u) {
            h.cursor->sub_step = 16u;
            h.vars->bytes[2] = 4u;
            h.set_area_draw_flags(h.user, 0u);
            ops.clear_rei_joined(h.user);
            h.scenario_dispatch(h.user, 0);
            h.set_flag(h.user, 5u);
            h.area_change(h.user, static_cast<i32>(kAreaCedarWoodsBunyan), tile_coord(0x32), tile_coord(0x12),
                          kAreaEntryLoad | kFacingDownRight);
        }
        break;
    case 16u:
        if (h.game_request(h.user) != kRequestMessage && h.vars->bytes[0] == 1u) {
            h.vars->bytes[0] = 2u;
            h.cursor->sub_step = 17u;
        }
        break;
    case 17u:
        if (h.vars->bytes[0] == 5u) {
            spawn_raid_pair(h, ops);
            h.cursor->sub_step = 18u;
        }
        break;
    case 25u:
        h.setup_party(h.user, 6);
        h.start_scroll(h.user, 2);
        h.cursor->sub_step = 26u;
        break;
    case 26u:
        if (h.vars->bytes[0] == 0x0Fu && ops.camera_moving(h.user) == 0u) {
            h.set_game_flags(h.user, static_cast<u16>(h.game_flags(h.user) ^ 0x10u));
            h.set_flag(h.user, 7u);
            h.clear_script(h.user);
            h.vars->clear_except_choice();
            h.cursor->timer = 0u;
            return_to_start(h);
        }
        break;
    default:
        if (h.cursor->sub_step <= 12u) {
            step_raid_early(h, ops);
        } else {
            step_raid_action(h, ops);
        }
        break;
    }
}

} // namespace bof3::domain::scenario::bunyan_raid
