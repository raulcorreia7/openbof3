#pragma once

#include <bof3/domain/scenario/runtime.hpp>

namespace bof3::domain::scenario::ogre_road {

struct OgreOps {
    void (*decrescendo_current_bgm)(void* user, i32 level, i32 ticks){};
    u8 (*active_cam_slot)(void* user){};
    void (*set_active_cam_slot)(void* user, u8 slot){};
    u8 (*spawned_flags)(void* user, u8 slot){};
    void (*spawn_cam_with_angles)(void* user, u8 slot, const SpawnCameraSpec& spec){};
    void (*spawn_ogre_actor)(void* user, u8 slot){};
    i16 (*camera_angle_x)(void* user){};
    i16 (*camera_angle_y)(void* user){};
    i16 (*camera_angle_z)(void* user){};
};

inline void step_ogre_road_late(Host& h, const OgreOps& ops) noexcept {
    switch (h.cursor->sub_step) {
    case 4u:
        if ((ops.spawned_flags(h.user, ops.active_cam_slot(h.user)) & kActorInUse) == 0u) {
            const u8 slot = h.find_free_spawned(h.user);
            ops.set_active_cam_slot(h.user, slot);
            if (slot != kSlotNone) {
                ops.spawn_cam_with_angles(h.user, slot, {-0x2AA, 0, kAngle45, 0x5Au});
            }
            h.vars->bytes[0] = static_cast<u8>(h.vars->bytes[0] + 1u);
            h.battle_encounter(h.user, tile_coord(0x43), tile_coord(0x38), 0x21);
            h.setup_party(h.user, 1);
            h.cursor->sub_step = 5u;
        }
        break;
    case 5u:
        if ((ops.spawned_flags(h.user, ops.active_cam_slot(h.user)) & kActorInUse) == 0u) {
            h.cursor->sub_step = 6u;
            h.vars->bytes[0] = static_cast<u8>(h.vars->bytes[0] + 1u);
        }
        break;
    case 6u:
        if (h.vars->bytes[0] == 5u) {
            h.battle_scripted(h.user, static_cast<i32>(kBattleWeretiger));
            h.cursor->sub_step = 7u;
        }
        break;
    case 8u:
        h.vars->bytes[0] = 0u;
        h.clear_script(h.user);
        h.set_flag(h.user, 8u);
        return_to_start(h);
        h.set_game_flags(h.user, static_cast<u16>(h.game_flags(h.user) & static_cast<u16>(~kFlagScrollLock)));
        break;
    default:
        break;
    }
}

inline void step_ogre_road(Host& h, const OgreOps& ops) noexcept {
    switch (h.cursor->sub_step) {
    case 0u:
        ops.decrescendo_current_bgm(h.user, static_cast<i32>(kBgmCueLevel), 0x20);
        h.cursor->timer = 32u;
        h.cursor->sub_step = 1u;
        break;
    case 1u: {
        const u16 prev = h.cursor->timer;
        h.cursor->timer = static_cast<u16>(prev - 1u);
        if (prev == 0u) {
            h.bgm_fade_out(h.user, h.bgm_id(h.user), static_cast<i32>(kBgmCueLevel), 0x20);
            h.vars->bytes[0] = 0u;
            h.setup_party(h.user, 0);
            h.cursor->sub_step = 2u;
        }
        break;
    }
    case 2u:
        if (h.vars->bytes[0] == 1u) {
            const u8 slot = h.find_free_spawned(h.user);
            ops.set_active_cam_slot(h.user, slot);
            if (slot != kSlotNone) {
                ops.spawn_cam_with_angles(h.user, slot,
                                          {-0x318, ops.camera_angle_y(h.user), ops.camera_angle_z(h.user), 0x1Eu});
            }
            h.cursor->sub_step = 3u;
        }
        break;
    case 3u:
        if ((ops.spawned_flags(h.user, ops.active_cam_slot(h.user)) & kActorInUse) == 0u) {
            const u8 actor_slot = h.find_free_spawned(h.user);
            if (actor_slot != kSlotNone) {
                ops.spawn_ogre_actor(h.user, actor_slot);
            }
            const u8 cam_slot = h.find_free_spawned(h.user);
            ops.set_active_cam_slot(h.user, cam_slot);
            if (cam_slot != kSlotNone) {
                ops.spawn_cam_with_angles(h.user, cam_slot,
                                          {ops.camera_angle_x(h.user), ops.camera_angle_y(h.user), 0x1C, 0xB4u});
            }
            h.cursor->sub_step = 4u;
            h.vars->bytes[0] = static_cast<u8>(h.vars->bytes[0] + 1u);
        }
        break;
    default:
        step_ogre_road_late(h, ops);
        break;
    }
}

} // namespace bof3::domain::scenario::ogre_road
