#pragma once

#include <bof3/domain/scenario/runtime.hpp>

namespace bof3::domain::scenario::wyndia_castle {

struct CastleOps {
    u8 (*camera_moving)(void* user){};
};

inline void step_wyndia_castle(Host& h, const CastleOps& ops) noexcept {
    switch (h.cursor->sub_step) {
    case 0u:
        if (h.game_request(h.user) != kRequestMessage) {
            h.vars->bytes[0] = 1u;
            h.setup_party(h.user, 0);
            h.cursor->sub_step = 1u;
        }
        break;
    case 1u:
        if (h.vars->bytes[0] == 0x08u) {
            h.cursor->sub_step = 2u;
            h.set_flag(h.user, 0x3Eu);
            h.area_change(h.user, static_cast<i32>(kAreaWyndiaCastle), tile_coord(30), tile_coord(39),
                          kAreaEntryLoad | kFacingUp);
        }
        break;
    case 2u:
        h.start_scroll(h.user, 1);
        h.set_flag(h.user, 3u);
        h.cursor->sub_step = 3u;
        break;
    case 3u:
        if (h.vars->bytes[0] == 0x11u) {
            h.vars->bytes[0] = 0u;
            h.cursor->sub_step = 4u;
            h.cursor->timer = 180u;
            h.set_area_draw_flags(h.user, 0u);
            h.area_change(h.user, static_cast<i32>(kAreaWyndiaCastle), tile_half_coord(89), tile_coord(16),
                          kAreaEntryLoad | kFacingUpRight);
        }
        break;
    case 4u: {
        const u16 prev = h.cursor->timer;
        h.cursor->timer = static_cast<u16>(prev - 1u);
        if (prev == 0u) {
            h.set_ui_mode(h.user, kUiSlowFadeIn);
            h.set_area_draw_flags(h.user, kAreaDrawAll);
            h.cursor->sub_step = 7u;
        }
        break;
    }
    case 7u:
        if (h.window_busy(h.user) == 0u) {
            h.vars->bytes[0] = 1u;
            h.cursor->sub_step = 10u;
        }
        break;
    case 10u:
        if (h.vars->bytes[0] == 2u && ops.camera_moving(h.user) == 0u) {
            h.clear_flag(h.user, 0x3Eu);
            h.set_flag(h.user, 3u);
            h.clear_script(h.user);
            h.vars->bytes[0] = 0u;
            return_to_start(h);
        }
        break;
    default:
        break;
    }
}

} // namespace bof3::domain::scenario::wyndia_castle
