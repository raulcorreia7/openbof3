#pragma once

#include <bof3/domain/scenario/runtime.hpp>

namespace bof3::domain::scenario::desert_lift {

inline constexpr u32 kMsgOasis = 21u;

struct OasisOps {
    void (*clear_nina_fatigue)(void* user){};
    void (*thread_wait_one)(void* user){};
};

inline void step_oasis_late(Host& h, const OasisOps& ops) noexcept {
    switch (h.cursor->sub_step) {
    case 7u:
        if (h.vars->bytes[0] == 0x24u) {
            h.set_ui_mode(h.user, kUiFadeOut);
            h.cursor->sub_step = 8u;
        }
        break;
    case 8u:
        if (h.window_busy(h.user) == 0u) {
            h.set_area_draw_flags(h.user, 0u);
            wait_message(h, kMsgOasis, 9u);
        }
        break;
    case 9u:
        if (h.game_request(h.user) != kRequestMessage) {
            ops.clear_nina_fatigue(h.user);
            h.rebuild_party(h.user);
            ops.thread_wait_one(h.user);
            h.set_game_request(h.user, 6u);
            h.cursor->sub_step = 10u;
        }
        break;
    case 10u:
        if (h.game_request(h.user) == kRequestIdle) {
            h.set_script(h.user);
            h.vars->bytes[0] = 0u;
            h.set_flag(h.user, 0x0Cu);
            h.area_change(h.user, static_cast<i32>(kAreaOasis), tile_coord(60), tile_coord(57), kFacingUp);
            h.set_request_type(h.user, kSlotNone);
            h.set_entry_mode(h.user, kSlotNone);
            h.cursor->sub_step = 11u;
        }
        break;
    case 11u:
        if (h.game_request(h.user) == kRequestIdle) {
            h.set_area_draw_flags(h.user, kAreaDrawAll);
            h.set_ui_mode(h.user, kUiFadeIn);
            h.cursor->sub_step = 12u;
        }
        break;
    case 12u:
        if (h.window_busy(h.user) == 0u) {
            h.set_game_flags(h.user, static_cast<u16>(h.game_flags(h.user) & static_cast<u16>(~kFlagScrollLock)));
            h.clear_script(h.user);
            return_to_start(h);
        }
        break;
    default:
        break;
    }
}

inline void step_oasis(Host& h, const OasisOps& ops) noexcept {
    switch (h.cursor->sub_step) {
    case 0u:
        if (h.vars->bytes[0] == 2u) {
            h.area_change(h.user, static_cast<i32>(kAreaOasis), tile_half_coord(60), tile_half_coord(55),
                          kAreaEntryLoad | kFacingUp);
            h.cursor->sub_step = 1u;
        }
        break;
    case 1u:
        if (h.vars->bytes[0] == 8u) {
            h.set_flag(h.user, 0x0Au);
            h.area_change(h.user, static_cast<i32>(kAreaOasis), tile_half_coord(21), tile_coord(35), kFacingRight);
            h.set_request_type(h.user, kSlotNone);
            h.set_entry_mode(h.user, kUiSlowFadeOut);
            h.cursor->sub_step = 2u;
        }
        break;
    case 2u:
        if (h.window_busy(h.user) == 0u) {
            h.cursor->sub_step = 3u;
        }
        break;
    case 3u:
        h.cursor->timer = static_cast<u16>(h.cursor->timer - 1u);
        if (h.cursor->timer == 0u) {
            h.set_ui_mode(h.user, kUiFadeIn);
            h.set_area_draw_flags(h.user, kAreaDrawAll);
            h.cursor->sub_step = 4u;
            h.vars->bytes[0] = static_cast<u8>(h.vars->bytes[0] + 1u);
        }
        break;
    case 4u:
        if (h.vars->bytes[0] == 0x0Au) {
            h.area_change(h.user, static_cast<i32>(kAreaOasis), tile_half_coord(60), tile_coord(13),
                          kAreaEntryLoad | kFacingRight);
            h.cursor->sub_step = 5u;
        }
        break;
    case 5u:
        if (h.vars->bytes[0] == 0x18u) {
            h.set_flag(h.user, 0x0Bu);
            h.area_change(h.user, static_cast<i32>(kAreaOasis), tile_coord(26), tile_coord(25),
                          kAreaEntryLoad | kFacingDownRight);
            h.cursor->sub_step = 6u;
        }
        break;
    case 6u:
        if (h.vars->bytes[0] == 0x1Bu) {
            h.area_change(h.user, static_cast<i32>(kAreaOasis), tile_coord(59), tile_half_coord(54),
                          kAreaEntryLoad | kFacingDown);
            h.cursor->sub_step = 7u;
        }
        break;
    default:
        step_oasis_late(h, ops);
        break;
    }
}

} // namespace bof3::domain::scenario::desert_lift
