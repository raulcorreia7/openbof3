#pragma once

// [bof3:wyndia.lower] Source: SCENA03 (emi/scenario/scena03/00 :: Scene_CheckWyndiaCell)
#include <bof3/systems/core/runtime.hpp>

namespace bof3::story::wyndia_lower {

inline constexpr u32 kMsgWyndiaLower = 32u;

inline constexpr u8 kSubLowerWarp = 3u;
inline constexpr u8 kSubLowerWaitWarp = 4u;
inline constexpr u8 kSubLowerWaitMsgReq = 5u;
inline constexpr u8 kSubLowerCutWarp = 6u;
inline constexpr u8 kSubLowerCutWait = 7u;
inline constexpr u8 kSubLowerFinish = 8u;
inline constexpr u8 kSubLowerMsgDone = 10u;
inline constexpr u8 kVarLowerFadeCue = 4u;
inline constexpr u8 kVarLowerFinishCue = 0x0Fu;
inline constexpr u16 kLowerFadeTicks = 60u;
inline constexpr u16 kLowerMsgRequestCode = 0x33u;
inline constexpr u16 kGameFlagLowerClear = 0x100u;
inline constexpr u32 kFlagLowerIntro = 0x15u;
inline constexpr i32 kLowerTileX = 45;
inline constexpr i32 kLowerTileY = 40;

void StepWyndiaLowerLate(Host& h) noexcept;

void StepWyndiaLower(Host& h) noexcept;

} // namespace bof3::story::wyndia_lower
