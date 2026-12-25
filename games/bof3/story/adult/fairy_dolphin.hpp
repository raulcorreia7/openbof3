#pragma once

// [bof3:steel_beach.dolphin] Source: SCENA10 / COMMU00 (emi/scenario/scena10/00 :: Scene_Scenario10TestArriveTrigger)
#include <bof3/systems/core/runtime.hpp>

namespace bof3::story::fairy_dolphin {

inline constexpr u8 kSubDolphinWaitFade = 3u;
inline constexpr u8 kSubDolphinWaitXa = 4u;
inline constexpr u8 kSubDolphinFadeIn = 5u;
inline constexpr u8 kSubDolphinFinish = 6u;
inline constexpr u8 kVarDolphinStart = 3u;
inline constexpr u8 kVarDolphinMid = 0x0Du;
inline constexpr u8 kVarDolphinFade = 0x10u;
inline constexpr u8 kCursorFlagClearMask = 0xFEu;
inline constexpr i32 kDolphinReturnTileX = 0x2D;
inline constexpr i32 kDolphinReturnTileY = 0x5E;

void StepFairyDolphin(Host& h) noexcept;

} // namespace bof3::story::fairy_dolphin
