#pragma once

#include <bof3/domain/scenario/runtime.hpp>

namespace bof3::domain::scenario::manor_infiltration {

inline constexpr u32 kMsgCourtyardRetreat = 48u;
inline constexpr u32 kMsgGuardCapture = 22u;

struct RoofOps {
    u8 (*member1_field_mode)(void* user){};
    i32 (*camera_turn_z)(void* user, i32 target, i32 step){};
};

inline void clear_manor_area_flags(Host& h) noexcept {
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

inline void step_manor_cutscene_late(Host& h) noexcept {
    switch (h.cursor->sub_step) {
    case 5u:
        if (h.vars->bytes[0] == 1u) {
            h.vars->bytes[2] = 0u;
            h.clear_script(h.user);
            return_to_start(h);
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
            h.area_change(h.user, static_cast<i32>(kAreaMcneilManor), tile_coord(0x5C), tile_coord(0x48), 0x93);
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
            return_to_start(h);
            h.set_game_flags(h.user, static_cast<u16>(h.game_flags(h.user) ^ kFlagScrollLock));
        }
        break;
    default:
        break;
    }
}

inline void step_manor_cutscene_entry(Host& h) noexcept {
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
            return_to_start(h);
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
        h.area_change(h.user, static_cast<i32>(kAreaMcneilManor), tile_coord(0x5E), tile_coord(0x49), entry);
        h.bgm_play(h.user, 0x21, static_cast<i32>(kBgmCueLevel), static_cast<i32>(kBgmCueShape));
    }
}

inline void step_manor_cutscene(Host& h) noexcept {
    switch (h.cursor->sub_step) {
    case 0u:
    case 4u:
        step_manor_cutscene_entry(h);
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
        step_manor_cutscene_late(h);
        break;
    }
}

inline void step_courtyard_retreat(Host& h) noexcept {
    switch (h.cursor->sub_step) {
    case 0u:
        h.set_script(h.user);
        wait_message(h, kMsgCourtyardRetreat, 1u);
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
        clear_manor_area_flags(h);
        h.clear_script(h.user);
        return_to_start(h);
        break;
    case 5u:
        finish_script_and_reset(h, true);
        h.vars->bytes[1] = h.test_flag(h.user, 0x3Au) == 0u ? 0u : 1u;
        break;
    default:
        break;
    }
}

inline void step_guard_capture(Host& h) noexcept {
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
            wait_message(h, kMsgGuardCapture, 3u);
        }
        break;
    case 3u:
        if (h.game_request(h.user) != kRequestMessage) {
            h.vars->bytes[2] = 0u;
            h.vars->bytes[0] = 0u;
            h.cursor->sub_step = 4u;
            h.area_change(h.user, static_cast<i32>(kAreaMcneilManorArea), tile_coord(38), tile_coord(25),
                          kAreaEntryLoad | kFacingDownLeft);
            h.set_prev_selection(h.user, 0x11u);
            h.set_game_flags(h.user, static_cast<u16>(h.game_flags(h.user) | 0x80u));
        }
        break;
    case 4u:
        h.clear_script(h.user);
        return_to_start(h);
        clear_manor_area_flags(h);
        break;
    default:
        break;
    }
}

inline void step_manor_roof_turn(Host& h, const RoofOps& ops) noexcept {
    switch (h.cursor->sub_step) {
    case 18u:
        if (h.vars->bytes[0] == 0x17u && ops.camera_turn_z(h.user, 0x5A, 2) == 0) {
            h.cursor->sub_step = 19u;
            h.vars->bytes[3] = 0u;
        }
        break;
    case 19u:
        if (++h.vars->bytes[3] == 6u) {
            h.vars->bytes[3] = 0u;
            h.vars->bytes[0] = 0x18u;
            h.cursor->sub_step = 20u;
        }
        break;
    case 20u:
        if (h.vars->bytes[0] == 0x18u && ops.camera_turn_z(h.user, 0x28, -2) == 0) {
            h.cursor->sub_step = 21u;
        }
        break;
    case 21u:
        if (h.vars->bytes[0] == 0x1Au) {
            h.vars->bytes[2] = 2u;
            h.cursor->sub_step = 22u;
            h.set_game_flags(h.user, static_cast<u16>(h.game_flags(h.user) ^ kFlagScrollLock));
            h.area_change(h.user, static_cast<i32>(kAreaMcneilManorRoof), tile_coord(0x27), tile_coord(9),
                          kAreaEntryLoad | kFacingDownRight);
        }
        break;
    case 22u:
        if (h.vars->bytes[0] == 7u) {
            h.vars->bytes[2] = 0u;
            h.clear_script(h.user);
            return_to_start(h);
        }
        break;
    default:
        break;
    }
}

inline void step_manor_roof_climb(Host& h, const RoofOps& ops) noexcept {
    if (h.cursor->sub_step >= 18u) {
        step_manor_roof_turn(h, ops);
        return;
    }
    switch (h.cursor->sub_step) {
    case 15u:
        if (ops.member1_field_mode(h.user) != 7u) {
            h.setup_party(h.user, 2);
            h.cursor->sub_step = 16u;
        }
        break;
    case 16u:
        if (h.vars->bytes[0] == 2u) {
            h.vars->bytes[2] = 1u;
            h.run_scenario(h.user, 0);
            h.cursor->sub_step = 17u;
            h.set_flag(h.user, 1u);
            h.area_change(h.user, static_cast<i32>(kAreaMcneilManorRoof), tile_coord(0x28), tile_coord(7),
                          kAreaEntryLoad | kFacingRight);
        }
        break;
    case 17u:
        if (h.vars->bytes[0] == 0x12u) {
            h.set_game_flags(h.user, static_cast<u16>(h.game_flags(h.user) | kFlagScrollLock));
            h.start_scroll(h.user, 1);
            h.cursor->sub_step = 18u;
        }
        break;
    default:
        break;
    }
}

inline void step_manor_roof(Host& h, const RoofOps& ops) noexcept {
    switch (h.cursor->sub_step) {
    case 0u:
        h.vars->bytes[2] = 1u;
        h.cursor->sub_step = 1u;
        h.area_change(h.user, static_cast<i32>(kAreaMcneilManorRoof), tile_coord(0x38), tile_coord(7), kAreaEntryLoad);
        break;
    case 1u:
        if (h.vars->bytes[0] == 1u) {
            h.set_ui_mode(h.user, kUiFadeIn);
            h.set_area_draw_flags(h.user, kAreaDrawAll);
            h.cursor->sub_step = 2u;
        }
        break;
    case 2u:
        if (h.vars->bytes[0] == 6u) {
            h.start_scroll(h.user, 0);
            h.cursor->sub_step = 6u;
        }
        break;
    case 6u:
        if (h.vars->bytes[0] == 7u) {
            h.vars->bytes[2] = 1u;
            h.cursor->sub_step = 7u;
            h.area_change(h.user, static_cast<i32>(kAreaMcneilManorRoof), tile_coord(0x37), tile_coord(9),
                          kAreaEntryLoad | kFacingUp);
        }
        break;
    case 7u:
        if (h.vars->bytes[0] == 9u) {
            h.set_flag(h.user, 0x15u);
            h.clear_script(h.user);
            return_to_start(h);
        }
        break;
    default:
        step_manor_roof_climb(h, ops);
        break;
    }
}

} // namespace bof3::domain::scenario::manor_infiltration
