#pragma once

#include <bof3/domain/scenario/runtime.hpp>

namespace bof3::domain::scenario::fairy_dolphin {

inline void step_fairy_dolphin(Host& h) noexcept {
    switch (h.cursor->sub_step) {
    case 0u:
        if (h.vars->bytes[0] == 3u) {
            h.cursor->sub_step = 1u;
        }
        break;
    case 1u:
        if (h.vars->bytes[0] == 0x0Du) {
            h.cursor->sub_step = 2u;
        }
        break;
    case 2u:
        if (h.vars->bytes[0] == 0x10u) {
            h.set_ui_mode(h.user, kUiFadeOut);
            h.cursor->sub_step = 3u;
        }
        break;
    case 3u:
        if (h.window_busy(h.user) == 0u) {
            h.vars->bytes[0] = static_cast<u8>(h.vars->bytes[0] + 1u);
            h.rebuild_party(h.user);
            h.bgm_pause(h.user, h.bgm_id(h.user));
            h.xa_start(h.user, 0, 1);
            h.set_area_draw_flags(h.user, 0u);
            h.cursor->sub_step = 4u;
        }
        break;
    case 4u:
        if (h.xa_idle(h.user) != 0u) {
            h.bgm_resume(h.user, h.bgm_id(h.user));
            h.cursor->flags = static_cast<u8>(h.cursor->flags & 0xFEu);
            h.set_flag(h.user, 2u);
            h.area_change(h.user, static_cast<i32>(kAreaFairyVillageDolphin), tile_coord(0x2D) + kCoordHalf,
                          tile_coord(0x5E), kAreaEntryLoad | kFacingRight);
            h.set_request_type(h.user, kSlotNone);
            h.set_entry_mode(h.user, kSlotNone);
            h.cursor->sub_step = 5u;
        }
        break;
    case 5u:
        if (h.window_busy(h.user) == 0u) {
            h.set_area_draw_flags(h.user, kAreaDrawAll);
            h.set_ui_mode(h.user, kUiFadeIn);
            h.cursor->sub_step = 6u;
        }
        break;
    case 6u:
        if (h.window_busy(h.user) == 0u) {
            h.vars->bytes[0] = static_cast<u8>(h.vars->bytes[0] + 1u);
            h.clear_script(h.user);
            h.set_game_flags(h.user, static_cast<u16>(h.game_flags(h.user) & static_cast<u16>(~kFlagScrollLock)));
            return_to_start(h);
        }
        break;
    default:
        break;
    }
}

} // namespace bof3::domain::scenario::fairy_dolphin
