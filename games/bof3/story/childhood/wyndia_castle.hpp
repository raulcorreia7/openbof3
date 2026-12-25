#pragma once

// [bof3:wyndia.castle] Source: SCENA03 (emi/scenario/scena03/00 :: Scene_CheckWyndiaStep)
#include <bof3/systems/core/runtime.hpp>

namespace bof3::story::wyndia_castle {

inline constexpr u8 kSubCastleWarpBalcony = 3u;
inline constexpr u8 kSubCastleWaitTimer = 4u;
inline constexpr u8 kSubCastleFadeIn = 7u;
inline constexpr u8 kSubCastleFinish = 10u;
inline constexpr u8 kVarCastleCue08 = 0x08u;
inline constexpr u8 kVarCastleCue11 = 0x11u;
inline constexpr u32 kFlagCastleTemp = 0x3Eu;
inline constexpr u32 kFlagCastleCleared = 3u;
inline constexpr u16 kCastleWaitTicks = 180u;
inline constexpr i32 kCastleHallTileX = 30;
inline constexpr i32 kCastleHallTileY = 39;
inline constexpr i32 kCastleBalconyHalfX = 89;
inline constexpr i32 kCastleBalconyTileY = 16;

struct CastleOps {
    u8 (*camera_moving)(void* user){};
};

void StepWyndiaCastle(Host& h, const CastleOps& ops) noexcept;

} // namespace bof3::story::wyndia_castle
