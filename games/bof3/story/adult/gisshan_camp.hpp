#pragma once

// [bof3:adult_mine.gisshan] Source: SCENA07 / SCENA08 (emi/scenario/scena08/00 :: Scene_CheckAdultArrive)
#include <bof3/systems/core/runtime.hpp>

namespace bof3::story::gisshan_camp {

inline constexpr usize kVolcanoSpawnCount = 12u;

inline constexpr u8 kSubGisshanFade = 3u;
inline constexpr u8 kSubGisshanPillar = 4u;
inline constexpr u8 kSubGisshanCam = 5u;
inline constexpr u8 kSubGisshanCue12 = 6u;
inline constexpr u8 kSubGisshanCue13 = 7u;
inline constexpr u8 kSubGisshanRocks = 8u;
inline constexpr u8 kSubGisshanBgm = 9u;
inline constexpr u8 kSubGisshanStart = 10u;
inline constexpr u8 kSubGisshanBattle = 11u;
inline constexpr u8 kSubGisshanFinish = 12u;

inline constexpr u8 kVarGisshanCue9 = 9u;
inline constexpr u8 kVarGisshanCue10 = 0x0Au;
inline constexpr u8 kVarGisshanCue12 = 0x0Cu;
inline constexpr u8 kVarGisshanCue13 = 0x0Du;
inline constexpr u8 kVarGisshanCue14 = 0x0Eu;
inline constexpr u8 kVarGisshanCue15 = 0x0Fu;
inline constexpr u8 kVarGisshanCue18 = 0x12u;

inline constexpr i32 kGisshanTileX = 74;
inline constexpr i32 kGisshanTileY = 34;
inline constexpr i32 kEncounterGisshan = 0x1E;
inline constexpr u16 kVolcanoPillarWaitTicks = 140u;
inline constexpr i32 kCamAnglePillar = -0x33E;
inline constexpr u8 kCamLayerPillar = 0xA0u;
inline constexpr i32 kCamAngleRocks = -0x2AA;
inline constexpr u8 kCamLayerRocks = 0x90u;
inline constexpr u32 kSeVolcanoBurst = 5u;
inline constexpr i32 kBgmGisshan = 0x5E;
inline constexpr u32 kFlagGisshanCleared = 3u;
inline constexpr u32 kFlagUrkanCampDone = 7u;
inline constexpr u8 kPrevUrkanCamp = 0x4Du;
inline constexpr i32 kCampEntryX = 0x120000;
inline constexpr i32 kCampEntryY = 0x180000;
inline constexpr i32 kUrkanMapX = 0x350000;
inline constexpr i32 kUrkanMapY = 0x230000;

struct GisshanOps {
    void (*spawn_lead_indicator)(void* user, u8 slot){};
    void (*set_member0_param)(void* user, u8 slot){};
    u8 (*member0_param)(void* user){};
    u8 (*spawned_flags)(void* user, u8 slot){};
    void (*spawn_volcano_pillar)(void* user, u8 slot){};
    void (*spawn_camera_current_z)(void* user, u8 slot, i32 angle_x, u8 layer){};
    void (*spawn_volcano_rocks)(void* user, u16 timer){};
};

void StepGisshanBattleLate(Host& h, const GisshanOps& ops) noexcept;

void StepGisshanBattle(Host& h, const GisshanOps& ops) noexcept;

void StepUrkanCamp(Host& h) noexcept;

} // namespace bof3::story::gisshan_camp
