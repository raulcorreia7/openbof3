#pragma once

#include <bof3/domain/scenario/runtime.hpp>

namespace bof3::domain::scenario::wyndia_lower {

inline constexpr u32 kMsgWyndiaLower = 32u;

inline void step_wyndia_lower_late(Host& h) noexcept {
    switch (h.cursor->sub_step) {
    case 6u:
        if (h.cursor->timer != 0u) {
            h.cursor->timer = static_cast<u16>(h.cursor->timer - 1u);
            break;
        }
        h.set_script(h.user);
        h.set_flag(h.user, 0x15u);
        h.vars->bytes[0] = 1u;
        h.area_change(h.user, static_cast<i32>(kAreaWyndiaLower), tile_coord(45), tile_coord(40),
                      kAreaEntryLoad | kFacingUpRight);
        h.cursor->sub_step = 7u;
        break;
    case 7u:
        if (h.window_busy(h.user) == 0u) {
            h.cursor->sub_step = 8u;
            h.vars->bytes[0] = static_cast<u8>(h.vars->bytes[0] + 1u);
        }
        break;
    case 8u:
        if (h.vars->bytes[0] == 0x0Fu) {
            h.vars->bytes[0] = 0u;
            h.clear_script(h.user);
            return_to_start(h);
        }
        break;
    case 10u:
        if (h.game_request(h.user) != kRequestMessage) {
            h.cursor->sub_step = 5u;
            h.set_game_flags(h.user, static_cast<u16>(h.game_flags(h.user) & static_cast<u16>(~0x100u)));
        }
        break;
    default:
        break;
    }
}

inline void step_wyndia_lower(Host& h) noexcept {
    switch (h.cursor->sub_step) {
    case 0u:
        h.setup_party(h.user, 0);
        h.cursor->sub_step = 1u;
        break;
    case 1u:
        if (h.vars->bytes[0] == 4u) {
            h.set_ui_mode(h.user, kUiFadeOut);
            h.cursor->timer = 60u;
            h.cursor->sub_step = 2u;
        }
        break;
    case 2u:
        if (h.window_busy(h.user) == 0u) {
            h.start_message(h.user, kMsgWyndiaLower);
            h.set_game_request(h.user, kRequestMessage);
            h.set_area_draw_flags(h.user, 0u);
            h.cursor->sub_step = 3u;
        }
        break;
    case 3u:
        if (h.game_request(h.user) != kRequestMessage) {
            h.area_change(h.user, static_cast<i32>(kAreaWyndiaLower), tile_coord(45), tile_coord(40),
                          kAreaEntryLoad | kFacingUp);
            h.set_entry_mode(h.user, kSlotNone);
            h.cursor->sub_step = 4u;
        }
        break;
    case 4u:
        if (h.window_busy(h.user) == 0u) {
            h.vars->bytes[0] = static_cast<u8>(h.vars->bytes[0] + 1u);
            h.clear_script(h.user);
            h.cursor->sub_step = 5u;
        }
        break;
    case 5u:
        if (h.game_request(h.user) == kRequestMessage && h.message_request(h.user) == 0x33u) {
            h.cursor->sub_step = 10u;
        }
        break;
    default:
        step_wyndia_lower_late(h);
        break;
    }
}

} // namespace bof3::domain::scenario::wyndia_lower
