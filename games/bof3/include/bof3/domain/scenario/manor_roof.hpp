#pragma once

#include <bof3/domain/scenario/runtime.hpp>

namespace bof3::domain::scenario::manor_infiltration {

struct RoofOps {
    u8 (*member1_field_mode)(void* user){};
    i32 (*camera_turn_z)(void* user, i32 target, i32 step){};
};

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
