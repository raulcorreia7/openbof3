#pragma once

#include <bof3/domain/scenario/runtime.hpp>

namespace bof3::domain::scenario::manor_courtyard {

inline constexpr u32 kMsgApproach = 10u;
inline constexpr u32 kMsgBoundary = 62u;

inline void complete_courtyard_gate(Host& h, u16 flag_xor, bool set_request_type) noexcept {
    h.clear_script(h.user);
    h.vars->bytes[1] = 0u;
    h.vars->bytes[2] = 0u;
    return_to_start(h);
    h.set_flag(h.user, 5u);
    h.set_flag(h.user, 6u);
    h.set_game_flags(h.user, static_cast<u16>(h.game_flags(h.user) ^ flag_xor));
    h.area_change(h.user, static_cast<i32>(kAreaMcneilManorCourtyard), tile_coord(0x31), tile_coord(0x4B),
                  kAreaEntryLoad | kFacingDown);
    if (set_request_type) {
        h.set_request_type(h.user, 1u);
    }
}

inline void step_approach_cutscene(Host& h) noexcept {
    switch (h.cursor->sub_step) {
    case 30u:
        if (h.game_request(h.user) == kRequestMessage) {
            break;
        }
        if (h.vars->bytes[0] == 0x64u) {
            h.vars->bytes[0] = 0u;
            h.cursor->sub_step = 31u;
            h.set_ui_mode(h.user, kUiLongFadeOut);
            h.rebuild_party(h.user);
            h.seq_fade_out(h.user, 0, 1, 4, 0x1E);
        } else if (h.vars->bytes[0] == 0x65u) {
            h.clear_script(h.user);
            h.vars->bytes[0] = 0u;
            return_to_start(h);
        }
        break;
    case 31u:
        h.xa_start(h.user, 0, 1);
        h.cursor->sub_step = 32u;
        break;
    case 32u:
        if (h.window_busy(h.user) != 0u) {
            break;
        }
        h.set_area_draw_flags(h.user, 0u);
        if (h.xa_idle(h.user) != 0u) {
            h.cursor->sub_step = 33u;
        }
        break;
    case 33u:
        h.set_ui_mode(h.user, kUiLongFadeIn);
        h.set_area_draw_flags(h.user, kAreaDrawAll);
        h.cursor->sub_step = 34u;
        break;
    case 34u:
        if (h.window_busy(h.user) == 0u) {
            h.bgm_play(h.user, 0x11, static_cast<i32>(kBgmCueLevel), static_cast<i32>(kBgmCueShape));
            wait_message(h, kMsgApproach, 35u);
        }
        break;
    case 35u:
        if (h.game_request(h.user) != kRequestMessage) {
            h.clear_script(h.user);
            return_to_start(h);
        }
        break;
    default:
        break;
    }
}

inline void step_manor_approach(Host& h) noexcept {
    switch (h.cursor->sub_step) {
    case 0u:
        h.cursor->sub_step = 1u;
        h.area_change(h.user, static_cast<i32>(kAreaMcneilManorArea), tile_coord(0x36), tile_coord(0x50),
                      kAreaEntryLoad);
        break;
    case 1u:
        h.set_area_draw_flags(h.user, kAreaDrawAll);
        h.cursor->sub_step = 2u;
        break;
    case 2u:
        if (h.vars->bytes[0] == 8u) {
            h.set_game_flags(h.user, static_cast<u16>(h.game_flags(h.user) | 6u));
            h.clear_script(h.user);
            h.vars->bytes[1] = 0u;
            h.vars->bytes[2] = 0u;
            return_to_start(h);
            h.set_flag(h.user, 4u);
        }
        break;
    case 5u:
    case 7u:
        h.setup_party(h.user, h.cursor->sub_step == 5u ? 1 : 2);
        h.cursor->sub_step = static_cast<u8>(h.cursor->sub_step + 1u);
        break;
    case 6u:
    case 8u:
        if (h.vars->bytes[0] == 0x22u) {
            complete_courtyard_gate(h, 0xB0u, false);
        }
        break;
    case 20u:
        if (h.vars->bytes[0] == 0x1Eu) {
            h.vars->bytes[2] = 0u;
            return_to_start(h);
            h.set_game_flags(h.user, static_cast<u16>(h.game_flags(h.user) ^ 0x80u));
            const i32 entry = h.party_size(h.user) == 3u ? (kAreaEntryLoad | kFacingDown) : 0x8B;
            h.area_change(h.user, static_cast<i32>(kAreaMcneilManorCourtyard), tile_coord(0x31), tile_coord(0x4B),
                          entry);
        }
        break;
    default:
        step_approach_cutscene(h);
        break;
    }
}

inline void step_wall_infiltration(Host& h) noexcept {
    switch (h.cursor->sub_step) {
    case 0u:
        h.cursor->sub_step = 1u;
        h.area_change(h.user, static_cast<i32>(kAreaMcneilManorArea), tile_coord(44), tile_coord(67), kAreaEntryLoad);
        break;
    case 1u:
        if (h.vars->bytes[0] == 8u) {
            h.set_game_flags(h.user, static_cast<u16>(h.game_flags(h.user) | 6u));
            h.clear_script(h.user);
            h.vars->bytes[1] = 0u;
            h.vars->bytes[2] = 0u;
            return_to_start(h);
            h.set_flag(h.user, 4u);
        }
        break;
    case 5u:
    case 7u:
        h.setup_party(h.user, h.cursor->sub_step == 5u ? 1 : 2);
        h.cursor->sub_step = static_cast<u8>(h.cursor->sub_step + 1u);
        break;
    case 6u:
    case 8u:
        if (h.vars->bytes[0] == 0x22u) {
            complete_courtyard_gate(h, 0x80u, true);
        }
        break;
    default:
        break;
    }
}

inline void show_boundary_warning(Host& h) noexcept {
    show_warning_step(h, kMsgBoundary, 0);
}

} // namespace bof3::domain::scenario::manor_courtyard
