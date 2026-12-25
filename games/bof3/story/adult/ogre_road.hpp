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

void StepOgreRoadLate(Host& h, const OgreOps& ops) noexcept;

void StepOgreRoad(Host& h, const OgreOps& ops) noexcept;

} // namespace bof3::story::ogre_road
