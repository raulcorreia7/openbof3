#pragma once

#include <bof3/domain/scenario/runtime.hpp>

namespace bof3::domain::scenario::manor_fights {

struct GalleryOps {
    i16 (*camera_angle_y)(void* user){};
};

inline void step_manor_fight(Host& h) noexcept {
    switch (h.cursor->sub_step) {
    case 0u:
        h.set_game_flags(h.user, static_cast<u16>(h.game_flags(h.user) | kFlagScrollLock));
        h.setup_party(h.user, 26);
        h.start_scroll(h.user, 1);
        h.cursor->sub_step = 1u;
        break;
    case 1u:
        if (h.vars->bytes[0] == 0x15u) {
            h.setup_party(h.user, 5);
            h.cursor->sub_step = 2u;
        }
        break;
    case 2u:
        if (h.vars->bytes[0] == 0x1Fu) {
            h.battle_encounter(h.user, tile_coord(5), tile_coord(55), 9);
            h.battle_scripted(h.user, static_cast<i32>(kBattleKassen));
            h.cursor->sub_step = 3u;
        }
        break;
    case 3u:
        if (h.vars->bytes[0] == 0x20u) {
            h.setup_party(h.user, 21);
            h.cursor->sub_step = 4u;
        }
        break;
    case 4u:
        if (h.vars->bytes[0] == 0x25u) {
            h.set_flag(h.user, 0x11u);
            h.set_game_flags(h.user, static_cast<u16>(h.game_flags(h.user) ^ kFlagScrollLock));
            h.clear_script(h.user);
            h.cursor->sub_step = 0u;
            h.cursor->step = 0;
        }
        break;
    default:
        break;
    }
}

inline bool spawn_gallery_camera(Host& h, const GalleryOps& ops, i32 angle_x, i32 angle_z) noexcept {
    const u8 slot = h.find_free_spawned(h.user);
    if (slot == kSlotNone) {
        return false;
    }
    const SpawnCameraSpec spec{
        .angle_x = angle_x,
        .angle_y = ops.camera_angle_y(h.user),
        .angle_z = angle_z,
        .layer = 0x14u,
    };
    h.spawn_camera_actor(h.user, slot, spec);
    return true;
}

inline void step_gallery_fight(Host& h, const GalleryOps& ops) noexcept {
    switch (h.cursor->sub_step) {
    case 0u:
        h.setup_party(h.user, 6);
        h.start_scroll(h.user, 2);
        h.cursor->sub_step = 1u;
        break;
    case 1u:
        if (h.vars->bytes[0] == 0x2Bu) {
            h.battle_encounter(h.user, tile_coord(0x10), tile_coord(7), 0x0A);
            h.cursor->sub_step = 2u;
        }
        break;
    case 2u:
        if (spawn_gallery_camera(h, ops, -0x2BA, 0x260)) {
            h.cursor->sub_step = 3u;
        }
        break;
    case 3u:
        if (h.vars->bytes[0] == 0x2Fu) {
            h.battle_scripted(h.user, static_cast<i32>(kBattleGaltel));
            h.cursor->sub_step = 4u;
        }
        break;
    case 4u:
        if (h.vars->bytes[0] == 0x30u) {
            h.setup_party(h.user, 0x16);
            h.cursor->sub_step = 5u;
        }
        break;
    case 5u:
        if (spawn_gallery_camera(h, ops, -0x2AA, kAngle45)) {
            h.cursor->sub_step = 6u;
        }
        break;
    case 6u:
        if (h.vars->bytes[0] == 0x31u) {
            h.set_flag(h.user, 0x12u);
            h.set_flag(h.user, 0x13u);
            finish_script_and_reset(h, false);
        }
        break;
    default:
        break;
    }
}

inline void request_upper_return(Host& h, i32 y_tile) noexcept {
    const i32 entry =
        kAreaEntryLoad | kAreaEntryAlt | (h.lead_char_id(h.user) == kCharRyuYoung ? kFacingUpRight : kFacingRight);
    h.area_change(h.user, static_cast<i32>(kAreaMcneilManor), tile_coord(y_tile == 26 ? 59 : 60), tile_coord(y_tile),
                  entry);
}

inline void step_upper_fight_late(Host& h) noexcept {
    switch (h.cursor->sub_step) {
    case 5u:
        if (h.vars->bytes[0] == 0x44u) {
            h.setup_party(h.user, h.lead_char_id(h.user) == kCharRyuYoung ? 23 : 24);
            h.cursor->sub_step = 6u;
        }
        break;
    case 6u:
        if (h.vars->bytes[0] == 0x46u) {
            h.vars->bytes[2] = 1u;
            h.cursor->sub_step = 7u;
            request_upper_return(h, 26);
            h.set_prev_selection(h.user, 0x22u);
        }
        break;
    case 7u:
        h.start_scroll(h.user, 4);
        h.cursor->sub_step = 8u;
        break;
    case 8u:
        if (h.vars->bytes[0] == 0x4Bu) {
            h.set_flag(h.user, 0x14u);
            h.vars->bytes[2] = 1u;
            h.cursor->sub_step = 10u;
            request_upper_return(h, 72);
        }
        break;
    case 10u:
        h.clear_script(h.user);
        h.cursor->sub_step = 0u;
        h.cursor->step = 0;
        break;
    default:
        break;
    }
}

inline void step_upper_fight(Host& h) noexcept {
    switch (h.cursor->sub_step) {
    case 0u:
        h.setup_party(h.user, h.lead_char_id(h.user) == kCharRyuYoung ? 8 : 9);
        h.cursor->sub_step = 1u;
        break;
    case 1u:
        if (h.vars->bytes[0] == 0x3Eu) {
            h.start_scroll(h.user, 3);
            h.cursor->sub_step = 2u;
        }
        break;
    case 2u:
        if (h.vars->bytes[0] == 0x41u) {
            h.play_se(h.user, area_se(4u));
            h.cursor->sub_step = 3u;
        }
        break;
    case 3u:
        if (h.vars->bytes[0] == 0x42u) {
            h.set_flag(h.user, 0x17u);
            h.battle_encounter(h.user, tile_coord(59), tile_half_coord(72), 0x0B);
            h.cursor->sub_step = 4u;
        }
        break;
    case 4u:
        if (h.vars->bytes[0] == 0x43u) {
            h.battle_scripted(h.user, static_cast<i32>(kBattleDoksen));
            h.cursor->sub_step = 5u;
        }
        break;
    default:
        step_upper_fight_late(h);
        break;
    }
}

} // namespace bof3::domain::scenario::manor_fights
