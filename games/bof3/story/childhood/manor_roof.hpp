#pragma once

// [bof3:mcneil_manor.roof] Source: SCENA02 (emi/scenario/scena02/00 :: Scene_CheckManorStep)
#include <bof3/systems/core/runtime.hpp>

namespace bof3::story::manor_infiltration {

inline constexpr u8 kSubRoofScrollEnd = 6u;
inline constexpr u8 kSubRoofFinish = 7u;
inline constexpr u8 kSubRoofClimbStart = 15u;
inline constexpr u8 kSubRoofClimbWarp = 16u;
inline constexpr u8 kSubRoofClimbScroll = 17u;
inline constexpr u8 kSubRoofTurnRight = 18u;
inline constexpr u8 kSubRoofTurnPause = 19u;
inline constexpr u8 kSubRoofTurnLeft = 20u;
inline constexpr u8 kSubRoofTurnWarp = 21u;
inline constexpr u8 kSubRoofTurnDone = 22u;

inline constexpr u8 kVarRoofCue6 = 6u;
inline constexpr u8 kVarRoofCue7 = 7u;
inline constexpr u8 kVarRoofCue9 = 9u;
inline constexpr u8 kVarRoofCue12 = 0x12u;
inline constexpr u8 kVarRoofCue17 = 0x17u;
inline constexpr u8 kVarRoofCue18 = 0x18u;
inline constexpr u8 kVarRoofCue1A = 0x1Au;
inline constexpr u8 kRoofTurnPauseTicks = 6u;
inline constexpr u8 kRoofWaitFieldMode = 7u;
inline constexpr i32 kRoofTurnTargetRight = 0x5A;
inline constexpr i32 kRoofTurnTargetLeft = 0x28;
inline constexpr u32 kFlagRoofReached = 0x15u;

inline constexpr i32 kRoofStartTileX = 0x38;
inline constexpr i32 kRoofFinishTileX = 0x37;
inline constexpr i32 kRoofClimbTileX = 0x28;
inline constexpr i32 kRoofTurnTileX = 0x27;
inline constexpr i32 kRoofTileY7 = 7;
inline constexpr i32 kRoofTileY9 = 9;

struct RoofOps {
    u8 (*member1_field_mode)(void* user){};
    i32 (*camera_turn_z)(void* user, i32 target, i32 step){};
};

void StepManorRoofTurn(Host& h, const RoofOps& ops) noexcept;

void StepManorRoofClimb(Host& h, const RoofOps& ops) noexcept;

void StepManorRoof(Host& h, const RoofOps& ops) noexcept;

} // namespace bof3::story::manor_infiltration
