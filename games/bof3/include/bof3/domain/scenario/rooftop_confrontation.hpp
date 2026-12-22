#pragma once

#include <bof3/domain/scenario/runtime.hpp>

namespace bof3::domain::scenario::rooftop_confrontation {

inline constexpr u32 kMsgEscape = 19u;

struct RooftopOps {
    i32 (*lead_tile_x)(void* user){};
    i32 (*lead_tile_y)(void* user){};
    void (*init_voice23)(void* user){};
    void (*set_scene_mode)(void* user, u8 mode){};
    i32 (*camera_turn_x)(void* user, i32 target, i32 step){};
};

inline void step_escape_sequence(Host& h) noexcept {
    switch (h.cursor->sub_step) {
    case 6u:
        if (h.vars->bytes[0] == 0x12u) {
            h.vars->bytes[2] = 3u;
            h.cursor->sub_step = 14u;
            h.cursor->flags = static_cast<u8>(h.cursor->flags | 1u);
            h.set_flag(h.user, 9u);
            h.area_change(h.user, static_cast<i32>(kAreaMountGlaus), tile_coord(0x48), tile_coord(6),
                          kAreaEntryLoad | kFacingLeft);
        }
        break;
    case 14u:
        if (h.vars->bytes[0] == 0x14u) {
            h.vars->bytes[2] = 4u;
            h.cursor->sub_step = 15u;
            h.area_change(h.user, static_cast<i32>(kAreaMountGlaus), tile_coord(0x4B), tile_coord(5), 0x88);
        }
        break;
    case 15u:
        h.cursor->timer = 120u;
        h.seq_stop(h.user, 0, 0);
        h.xa_start(h.user, 0, 1);
        h.cursor->sub_step = 16u;
        [[fallthrough]];
    case 16u: {
        const u16 prev = h.cursor->timer;
        h.cursor->timer = static_cast<u16>(prev - 1u);
        if (prev == 0u) {
            h.play_se(h.user, area_se(4u));
            wait_message(h, kMsgEscape, 17u);
        }
        break;
    }
    case 17u:
        if (h.game_request(h.user) != kRequestMessage) {
            h.set_ui_mode(h.user, kUiLongFadeIn);
            h.set_area_draw_flags(h.user, kAreaDrawAll);
            h.cursor->sub_step = 18u;
        }
        break;
    case 18u:
        if (h.window_busy(h.user) == 0u) {
            h.vars->bytes[0] = 6u;
            h.cursor->sub_step = 19u;
            h.rebuild_party(h.user);
            h.bgm_play(h.user, 0x1D, static_cast<i32>(kBgmCueLevel), static_cast<i32>(kBgmCueShape));
            h.set_game_flags(h.user, static_cast<u16>(h.game_flags(h.user) | 0x80u));
        }
        break;
    case 19u:
        if (h.vars->bytes[0] == 0x0Bu) {
            h.clear_script(h.user);
            h.vars->bytes[2] = 7u;
            h.vars->bytes[3] = 0u;
            h.cursor->sub_step = 0u;
            h.cursor->step = 8;
        }
        break;
    default:
        break;
    }
}

inline void step_nue_battle(Host& h) noexcept {
    switch (h.cursor->sub_step) {
    case 55u:
        if (h.vars->bytes[0] == 0x1Fu) {
            h.start_scroll(h.user, 1);
            h.cursor->sub_step = 56u;
        }
        break;
    case 56u:
        if (h.vars->bytes[0] == 0x20u) {
            h.battle_encounter(h.user, tile_coord(30), tile_coord(26), 2);
            h.start_scroll(h.user, 2);
            h.cursor->sub_step = 57u;
        }
        break;
    case 57u:
        if (h.vars->bytes[0] == 0x23u) {
            h.cursor->sub_step = 58u;
            h.battle_scripted(h.user, static_cast<i32>(kBattleNueMountGlaus));
        }
        break;
    case 58u:
        if (h.vars->bytes[0] == 0x24u) {
            h.cursor->sub_step = 59u;
            h.set_game_flags(h.user, static_cast<u16>(h.game_flags(h.user) ^ 0x80u));
        }
        break;
    case 59u:
        h.cursor->sub_step = 60u;
        h.vars->bytes[0] = 40u;
        break;
    case 60u:
        if (h.vars->bytes[0] == 40u) {
            h.vars->bytes[1] = 0u;
            h.vars->bytes[2] = 0u;
            return_to_start(h);
            h.cursor->timer = 0u;
            h.clear_script(h.user);
            h.set_flag(h.user, 10u);
        }
        break;
    default:
        break;
    }
}

inline void step_rooftop_wait(Host& h, const RooftopOps& ops) noexcept {
    switch (h.cursor->sub_step) {
    case 3u:
        if (++h.cursor->timer >= 180u) {
            h.play_se(h.user, area_se(7u));
            h.cursor->timer = 0u;
            h.vars->bytes[0] = 8u;
            h.cursor->sub_step = 4u;
        }
        break;
    case 4u:
        if (ops.camera_turn_x(h.user, -0x3C, 2) == 0) {
            h.cursor->sub_step = 5u;
        }
        break;
    case 5u:
        if (++h.cursor->timer >= 110u) {
            h.cursor->timer = 0u;
            h.cursor->sub_step = 6u;
            h.vars->bytes[0] = 15u;
        }
        break;
    default:
        break;
    }
}

inline void step_rooftop_opening(Host& h, const RooftopOps& ops) noexcept {
    if (h.cursor->sub_step >= 3u) {
        step_rooftop_wait(h, ops);
        return;
    }
    switch (h.cursor->sub_step) {
    case 0u: {
        const i32 x = ops.lead_tile_x(h.user);
        const i32 y = ops.lead_tile_y(h.user);
        if ((x == 0x1B || x == 0x1C) && y < 0x24) {
            h.set_script(h.user);
            h.cursor->timer = 0u;
            h.cursor->sub_step = 1u;
            h.vars->bytes[0] = 1u;
            h.vars->bytes[3] = 0u;
            ops.init_voice23(h.user);
            h.setup_party(h.user, 6);
            h.start_scroll(h.user, 0);
            ops.set_scene_mode(h.user, 1u);
        }
        break;
    }
    case 1u:
        if (h.vars->bytes[0] == 3u && ops.camera_turn_x(h.user, -0x5A, -2) == 0) {
            h.cursor->sub_step = 2u;
        }
        break;
    case 2u:
        if (++h.cursor->timer >= 110u) {
            h.vars->bytes[0] = 5u;
            h.cursor->timer = 0u;
            h.cursor->sub_step = 3u;
            h.play_se(h.user, area_se(0u));
            ops.set_scene_mode(h.user, 2u);
        }
        break;
    default:
        break;
    }
}

inline void step_rooftop_confrontation(Host& h, const RooftopOps& ops) noexcept {
    if (h.cursor->sub_step <= 5u) {
        step_rooftop_opening(h, ops);
    } else if (h.cursor->sub_step >= 55u) {
        step_nue_battle(h);
    } else {
        step_escape_sequence(h);
    }
}

} // namespace bof3::domain::scenario::rooftop_confrontation
