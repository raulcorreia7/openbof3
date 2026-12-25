#pragma once

// [bof3:adult_mine.ogre_road] Source: SCENA08 / BOSS034 (emi/scenario/scena08/00 :: Scene_CheckAdultArrive,
// Boss034_Mikba)
#include <bof3/systems/core/runtime.hpp>

namespace bof3::story::ogre_road {

inline constexpr u8 kSubOgreCue4 = 3u;
inline constexpr u8 kSubOgreBattlePrep = 4u;
inline constexpr u8 kSubOgreWaitCam = 5u;
inline constexpr u8 kSubOgreScripted = 6u;
inline constexpr u8 kSubOgreWaitDone = 7u;
inline constexpr u8 kSubOgreFinish = 8u;

inline constexpr i32 kOgreBgmFadeTicks = 0x20;
inline constexpr u16 kOgreFadeWaitTicks = 32u;
inline constexpr i32 kOgreCam1AngleX = -0x318;
inline constexpr u8 kOgreCam1Layer = 0x1Eu;
inline constexpr i32 kOgreCam2AngleZ = 0x1C;
inline constexpr u8 kOgreCam2Layer = 0xB4u;
inline constexpr i32 kOgreCam3AngleX = -0x2AA;
inline constexpr u8 kOgreCam3Layer = 0x5Au;
inline constexpr i32 kOgreEncounterTileX = 0x43;
inline constexpr i32 kOgreEncounterTileY = 0x38;
inline constexpr i32 kEncounterWeretiger = 0x21;
inline constexpr u8 kVarOgreBattleCue = 5u;
inline constexpr u32 kFlagOgreRoadDone = 8u;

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

inline void StepOgreRoadLate(Host& h, const OgreOps& ops) noexcept {
    switch (h.cursor->sub_step) {
    case kSubOgreBattlePrep:
        if ((ops.spawned_flags(h.user, ops.active_cam_slot(h.user)) & kActorInUse) == 0u) {
            const u8 slot = h.find_free_spawned(h.user);
            ops.set_active_cam_slot(h.user, slot);
            if (slot != kSlotNone) {
                ops.spawn_cam_with_angles(h.user, slot, {kOgreCam3AngleX, 0, kAngle45, kOgreCam3Layer});
            }
            h.vars->bytes[0] = static_cast<u8>(h.vars->bytes[0] + 1u);
            h.battle_encounter(h.user, TileCoord(kOgreEncounterTileX), TileCoord(kOgreEncounterTileY),
                               kEncounterWeretiger);
            h.setup_party(h.user, 1);
            h.cursor->sub_step = kSubOgreWaitCam;
        }
        break;
    case kSubOgreWaitCam:
        if ((ops.spawned_flags(h.user, ops.active_cam_slot(h.user)) & kActorInUse) == 0u) {
            h.cursor->sub_step = kSubOgreScripted;
            h.vars->bytes[0] = static_cast<u8>(h.vars->bytes[0] + 1u);
        }
        break;
    case kSubOgreScripted:
        if (h.vars->bytes[0] == kVarOgreBattleCue) {
            h.battle_scripted(h.user, static_cast<i32>(kBattleWeretiger));
            h.cursor->sub_step = kSubOgreWaitDone;
        }
        break;
    case kSubOgreFinish:
        h.vars->bytes[0] = 0u;
        h.clear_script(h.user);
        h.set_flag(h.user, kFlagOgreRoadDone);
        ReturnToStart(h);
        h.set_game_flags(h.user, static_cast<u16>(h.game_flags(h.user) & static_cast<u16>(~kFlagScrollLock)));
        break;
    default:
        break;
    }
}

inline void StepOgreRoad(Host& h, const OgreOps& ops) noexcept {
    switch (h.cursor->sub_step) {
    case 0u:
        ops.decrescendo_current_bgm(h.user, static_cast<i32>(kBgmCueLevel), kOgreBgmFadeTicks);
        h.cursor->timer = kOgreFadeWaitTicks;
        h.cursor->sub_step = 1u;
        break;
    case 1u: {
        const u16 prev = h.cursor->timer;
        h.cursor->timer = static_cast<u16>(prev - 1u);
        if (prev == 0u) {
            h.bgm_fade_out(h.user, h.bgm_id(h.user), static_cast<i32>(kBgmCueLevel), kOgreBgmFadeTicks);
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
                ops.spawn_cam_with_angles(
                    h.user, slot,
                    {kOgreCam1AngleX, ops.camera_angle_y(h.user), ops.camera_angle_z(h.user), kOgreCam1Layer});
            }
            h.cursor->sub_step = kSubOgreCue4;
        }
        break;
    case kSubOgreCue4:
        if ((ops.spawned_flags(h.user, ops.active_cam_slot(h.user)) & kActorInUse) == 0u) {
            const u8 actor_slot = h.find_free_spawned(h.user);
            if (actor_slot != kSlotNone) {
                ops.spawn_ogre_actor(h.user, actor_slot);
            }
            const u8 cam_slot = h.find_free_spawned(h.user);
            ops.set_active_cam_slot(h.user, cam_slot);
            if (cam_slot != kSlotNone) {
                ops.spawn_cam_with_angles(
                    h.user, cam_slot,
                    {ops.camera_angle_x(h.user), ops.camera_angle_y(h.user), kOgreCam2AngleZ, kOgreCam2Layer});
            }
            h.cursor->sub_step = kSubOgreBattlePrep;
            h.vars->bytes[0] = static_cast<u8>(h.vars->bytes[0] + 1u);
        }
        break;
    default:
        StepOgreRoadLate(h, ops);
        break;
    }
}

} // namespace bof3::story::ogre_road
