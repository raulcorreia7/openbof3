#pragma once

// [bof3:arena.garr] Source: SCENA05 / BOSS022 (emi/scenario/scena05/00 :: Boss022_ContestGarr)
#include <bof3/systems/core/runtime.hpp>

namespace bof3::story::garr_match {

inline constexpr u32 kMsgGarrPrompt = 132u;

inline constexpr u8 kSubGarrEnter = 3u;
inline constexpr u8 kSubGarrFadeOut = 4u;
inline constexpr u8 kSubGarrWaitFade = 5u;
inline constexpr u8 kSubGarrArenaWarp = 6u;
inline constexpr u8 kSubGarrShowArena = 7u;
inline constexpr u8 kSubGarrScroll = 8u;
inline constexpr u8 kSubGarrMusic = 9u;
inline constexpr u8 kSubGarrBattle = 10u;
inline constexpr u8 kSubGarrPostBattle = 11u;
inline constexpr u8 kSubGarrOutroFade = 12u;
inline constexpr u8 kSubGarrOutroBlackout = 13u;
inline constexpr u8 kSubGarrOutroWarp = 14u;
inline constexpr u8 kSubGarrOutroShow = 15u;
inline constexpr u8 kSubGarrOutroFinish = 16u;

inline constexpr u8 kVarGarrCue3 = 3u;
inline constexpr u8 kVarGarrCue7 = 7u;
inline constexpr u8 kVarGarrCue8 = 8u;
inline constexpr u8 kVarGarrCue11 = 0x0Bu;
inline constexpr u8 kVarGarrCue12 = 0x0Cu;
inline constexpr u8 kVarGarrCue20 = 0x14u;

inline constexpr u32 kFlagGarrIntro = 0x2Du;
inline constexpr u32 kFlagGarrEnter = 0x2Eu;
inline constexpr u32 kFlagGarrDefeated = 0x2Fu;
inline constexpr u32 kFlagGarrCleared = 0x3Du;
inline constexpr u8 kPrevGarrEnter = 0x4Fu;
inline constexpr u32 kSeGarrCue = 8u;
inline constexpr u32 kSeGarrBattle = 9u;
inline constexpr i32 kBgmGarrBattle = 0x66;
inline constexpr i32 kBgmGarrOutro = 0x6A;
inline constexpr i32 kBgmGarrOutroShape = 0x10;
inline constexpr i32 kEncounterGarr = 0x16;
inline constexpr i32 kPartyPresetGarrPost = 3;
inline constexpr i32 kScenarioGarrAlt = 3;

inline constexpr i32 kGarrIntroTileX = 32;
inline constexpr i32 kGarrIntroTileY = 10;
inline constexpr i32 kGarrHallTileX = 129;
inline constexpr i32 kGarrHallTileY = 7;
inline constexpr i32 kGarrArenaTileX = 198;
inline constexpr i32 kGarrArenaTileY = 15;
inline constexpr i32 kGarrOutroTileY = 11;

struct GarrOps {
    i32 (*lead_pos_x)(void* user){};
    i32 (*lead_pos_y)(void* user){};
};

void StepGarrEarlyConfirm(Host& h) noexcept;

void StepGarrEarly(Host& h) noexcept;

void StepGarrMid(Host& h, const GarrOps& ops) noexcept;

void StepGarrLate(Host& h) noexcept;

void StepGarrMatch(Host& h, const GarrOps& ops) noexcept;

void ShowGarrPrompt(Host& h) noexcept;

} // namespace bof3::story::garr_match
