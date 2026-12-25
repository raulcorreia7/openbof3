#pragma once

// [bof3:adult_wyndia.factory] Source: SCENA09 (emi/scenario/scena09/00 :: Scene_Scenario9TestStepTrigger)
#include <bof3/systems/core/runtime.hpp>

namespace bof3::story::momo_tower {

inline constexpr u32 kMsgFactoryA = 75u;
inline constexpr u32 kMsgFactoryB = 76u;

inline constexpr u8 kSubFactoryBattle = 3u;
inline constexpr u8 kSubFactoryFadeOut = 4u;
inline constexpr u8 kSubFactoryWarp = 5u;
inline constexpr u8 kSubFactoryFadeIn = 6u;
inline constexpr u8 kSubFactoryWaitFade = 7u;
inline constexpr u8 kSubFactoryFinish = 8u;
inline constexpr u8 kSubFactoryPromptA = 20u;
inline constexpr u8 kSubFactoryPromptAWait = 21u;
inline constexpr u8 kSubFactoryPromptADone = 22u;
inline constexpr u8 kSubFactoryPromptB = 30u;
inline constexpr u8 kSubFactoryPromptBWait = 31u;
inline constexpr u8 kSubCampWaitXa = 3u;
inline constexpr u8 kSubCampDone = 4u;

inline constexpr u8 kFactorySkipFieldMode = 3u;
inline constexpr i32 kFactoryPresetStart = 5;
inline constexpr i32 kFactoryPresetSpawn = 6;
inline constexpr i32 kFactoryPresetPost = 9;
inline constexpr i32 kFactoryPresetPrompt = 8;
inline constexpr u8 kVarFactoryCue0A = 0x0Au;
inline constexpr u8 kVarFactoryCue0E = 0x0Eu;
inline constexpr u8 kVarFactoryCue19 = 0x19u;
inline constexpr u8 kVarFactoryCue25 = 0x25u;
inline constexpr u8 kVarFactoryCue28 = 0x28u;
inline constexpr u8 kVarFactoryCue32 = 0x32u;
inline constexpr i32 kFactoryEncounterCoord = 0xE8000;
inline constexpr i32 kEncounterShroom = 0x36;
inline constexpr i32 kFactoryWarpX = 0xA8000;
inline constexpr i32 kFactoryWarpY = 0xB0000;
inline constexpr u8 kPrevFactoryWarp = 0x61u;
inline constexpr u32 kSeFactoryFadeIn = 12u;
inline constexpr u32 kFlagFactoryCleared = 0x1Eu;
inline constexpr u32 kFlagFactoryPromptDone = 0x2Cu;

inline constexpr i32 kCampHalfX = 61;
inline constexpr i32 kCampTileY = 11;
inline constexpr u8 kVarCampXaCue = 0x0Fu;
inline constexpr i32 kTowerMapX = 41;
inline constexpr i32 kTowerMapY = 50;
inline constexpr u32 kFlagPlantCampDone = 0x2Eu;
inline constexpr u16 kGameFlagCampXor = 0x0Eu;

struct FactoryOps {
    u8 (*member2_field_mode)(void* user){};
    void (*spawn_slug_actor)(void* user, u8 slot){};
};

void StepFactoryPrompts(Host& h) noexcept;

void StepFactoryBossExit(Host& h) noexcept;

void StepFactoryBoss(Host& h, const FactoryOps& ops) noexcept;

void StepPlantCamp(Host& h) noexcept;

} // namespace bof3::story::momo_tower
