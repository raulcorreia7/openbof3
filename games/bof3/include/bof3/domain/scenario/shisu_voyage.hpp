#pragma once

#include <bof3/domain/scenario/runtime.hpp>

namespace bof3::domain::scenario::shisu_voyage {

inline constexpr u32 kMsgBoatA = 6u;
inline constexpr u32 kMsgBoatB = 7u;
inline constexpr u32 kMsgMissingIngredients = 53u;

struct ShisuOps {
    u16 (*item_count)(void* user, u32 category, u32 item_id, i32 mode){};
};

struct BoatOps {
    u8 (*lead_facing)(void* user){};
    void (*reset_camera_offset_y)(void* user){};
    u8 (*camera_moving)(void* user){};
};

inline bool has_all_shisu_ingredients(Host& h, const ShisuOps& ops) noexcept {
    return ops.item_count(h.user, kItemCategoryItem, kItemShalySeed, 0) != 0u &&
           ops.item_count(h.user, kItemCategoryItem, kItemVinegar, 0) != 0u &&
           ops.item_count(h.user, kItemCategoryItem, kItemHorseradish, 0) != 0u &&
           ops.item_count(h.user, kItemCategoryItem, kItemMackerel, 0) != 0u;
}

inline void step_shisu_cook(Host& h) noexcept {
    switch (h.cursor->sub_step) {
    case 11u:
        wait_message(h, kMsgMissingIngredients, 12u);
        break;
    case 12u:
        if (h.game_request(h.user) != kRequestMessage && h.vars->bytes[0] == 6u) {
            finish_script_and_reset(h, true);
        }
        break;
    case 15u:
        h.vars->bytes[0] = 1u;
        h.setup_party(h.user, 5);
        h.cursor->sub_step = 16u;
        break;
    case 16u:
        if (h.game_request(h.user) != kRequestMessage && h.vars->bytes[0] == 5u) {
            h.clear_script(h.user);
            h.set_flag(h.user, 9u);
            h.vars->clear_except_choice();
            return_to_start(h);
        }
        break;
    default:
        break;
    }
}

inline void step_shisu_ingredients(Host& h, const ShisuOps& ops) noexcept {
    switch (h.cursor->sub_step) {
    case 0u:
        if (h.game_request(h.user) != kRequestMessage) {
            h.vars->bytes[0] = 1u;
            h.setup_party(h.user, 4);
            h.cursor->sub_step = 1u;
        }
        break;
    case 1u:
        if (h.vars->bytes[0] == 6u) {
            h.set_flag(h.user, 6u);
            h.clear_script(h.user);
            h.vars->clear_except_choice();
            return_to_start(h);
        }
        break;
    case 10u:
        if (h.game_request(h.user) != kRequestMessage) {
            h.cursor->sub_step = has_all_shisu_ingredients(h, ops) ? 15u : 11u;
        }
        break;
    default:
        step_shisu_cook(h);
        break;
    }
}

inline void step_boat_voyage_fade(Host& h) noexcept {
    switch (h.cursor->sub_step) {
    case 3u:
        if (h.vars->bytes[0] == 2u) {
            h.vars->bytes[0] = 0u;
            h.vars->bytes[2] = 2u;
            h.cursor->sub_step = 4u;
            h.area_change(h.user, static_cast<i32>(kAreaZigBoat), 0x50000, 0x5D0000, kAreaEntryLoad | kFacingRight);
            h.set_entry_mode(h.user, kSlotNone);
        }
        break;
    case 4u:
        if (h.vars->bytes[0] == 1u) {
            h.vars->bytes[0] = 0u;
            h.vars->bytes[2] = 0u;
            h.cursor->sub_step = 5u;
            h.area_change(h.user, static_cast<i32>(kAreaZigBoatArrival), 0x190000, 0x190000, kAreaEntryLoad);
            h.set_prev_selection(h.user, 0x92u);
        }
        break;
    case 5u:
    case 6u:
    case 7u:
        h.cursor->sub_step = static_cast<u8>(h.cursor->sub_step + 1u);
        break;
    default:
        break;
    }
}

inline void step_boat_voyage_early(Host& h, const BoatOps& ops) noexcept {
    if (h.cursor->sub_step == 4u && h.vars->bytes[0] == 1u) {
        ops.reset_camera_offset_y(h.user);
    }
    if (h.cursor->sub_step >= 3u) {
        step_boat_voyage_fade(h);
        return;
    }
    switch (h.cursor->sub_step) {
    case 0u: {
        h.set_game_flags(h.user, static_cast<u16>(h.game_flags(h.user) | kFlagScrollLock));
        h.cursor->sub_step = 1u;
        const u8 f = ops.lead_facing(h.user);
        if (f == kFacingDownLeft) {
            h.setup_party(h.user, 3);
        } else if (f == kFacingLeft) {
            h.setup_party(h.user, 1);
        } else if (f == kFacingUpLeft) {
            h.setup_party(h.user, 4);
        }
        break;
    }
    case 1u:
        if (h.vars->bytes[0] == 1u) {
            h.set_ui_mode(h.user, kUiLongFadeOut);
            h.cursor->sub_step = 2u;
        }
        break;
    case 2u:
        if (h.window_busy(h.user) == 0u) {
            h.set_area_draw_flags(h.user, 0u);
            h.cursor->sub_step = 3u;
        }
        break;
    default:
        break;
    }
}

inline void step_boat_voyage_end(Host& h) noexcept {
    switch (h.cursor->sub_step) {
    case 13u:
        if (h.window_busy(h.user) == 0u) {
            h.set_area_draw_flags(h.user, 0u);
            h.cursor->sub_step = 14u;
        }
        break;
    case 14u:
        if (h.vars->bytes[0] == 3u) {
            h.vars->bytes[2] = 3u;
            h.vars->bytes[0] = 0u;
            h.cursor->sub_step = 15u;
            h.set_flag(h.user, 2u);
            h.area_change(h.user, static_cast<i32>(kAreaZigBoat), 0x70000, 0x5C0000, kAreaEntryLoad | kFacingDownLeft);
        }
        break;
    case 15u:
        if (h.vars->bytes[0] == 0x14u) {
            h.set_flag(h.user, 0u);
            h.set_flag(h.user, 4u);
            h.set_game_flags(h.user, static_cast<u16>(h.game_flags(h.user) ^ kFlagScrollLock));
            finish_script_and_reset(h, true);
        }
        break;
    case 0x32u:
        wait_message(h, kMsgBoatA, 0x33u);
        break;
    case 0x33u:
        if (h.game_request(h.user) != kRequestMessage) {
            h.clear_script(h.user);
            return_to_start(h);
        }
        break;
    case 0x3Cu:
        wait_message(h, kMsgBoatB, 0x33u);
        break;
    default:
        break;
    }
}

inline void step_boat_voyage_late(Host& h, const BoatOps& ops) noexcept {
    if (h.cursor->sub_step >= 13u) {
        step_boat_voyage_end(h);
        return;
    }
    switch (h.cursor->sub_step) {
    case 8u:
        if (h.vars->bytes[0] == 1u) {
            h.vars->bytes[0] = 0u;
            h.cursor->sub_step = 9u;
            h.set_flag(h.user, 1u);
            h.area_change(h.user, static_cast<i32>(kAreaZigBoat), 0x50000, 0x5D0000, kAreaEntryLoad | kFacingDownRight);
        }
        break;
    case 9u:
        if (h.vars->bytes[0] == 2u) {
            h.vars->bytes[0] = 0u;
            h.vars->bytes[2] = 1u;
            h.cursor->sub_step = 10u;
            h.area_change(h.user, static_cast<i32>(kAreaZigBoat), 0x200000, 0x2F0000, kAreaEntryLoad | kFacingDown);
        }
        break;
    case 10u:
        h.start_scroll(h.user, 0);
        h.advance_scroll(h.user, 0x498);
        ops.reset_camera_offset_y(h.user);
        h.cursor->sub_step = 11u;
        break;
    case 11u:
        if (ops.camera_moving(h.user) == 0u) {
            h.vars->bytes[0] = 1u;
            h.cursor->sub_step = 12u;
        }
        [[fallthrough]];
    case 12u:
        if (h.vars->bytes[0] == 2u) {
            h.set_ui_mode(h.user, kUiLongFadeOut);
            h.cursor->sub_step = 13u;
        }
        break;
    default:
        break;
    }
}

inline void step_boat_voyage(Host& h, const BoatOps& ops) noexcept {
    if (h.cursor->sub_step <= 7u) {
        step_boat_voyage_early(h, ops);
    } else {
        step_boat_voyage_late(h, ops);
    }
}

inline void step_boat_arrival(Host& h) noexcept {
    if (h.cursor->sub_step == 0u) {
        if (h.game_request(h.user) != kRequestMessage) {
            h.vars->bytes[0] = 1u;
            h.setup_party(h.user, 0);
            h.cursor->sub_step = 1u;
        }
    } else if (h.cursor->sub_step == 1u && h.vars->bytes[0] == 3u) {
        h.set_flag(h.user, 5u);
        h.clear_script(h.user);
        return_to_start(h);
    }
}

} // namespace bof3::domain::scenario::shisu_voyage
