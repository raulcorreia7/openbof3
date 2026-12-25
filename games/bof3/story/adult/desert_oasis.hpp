#pragma once

// [bof3:caer_xhan.oasis] Source: SCENA14 (emi/scenario/scena14/00 :: Scene_Scenario14TestArriveTrigger)
#include <bof3/systems/core/runtime.hpp>

namespace bof3::story::desert_lift {

inline constexpr u32 kMsgOasis = 21u;

inline constexpr u8 kSubOasisWaitTimer = 3u;
inline constexpr u8 kSubOasisWalkNorth = 4u;
inline constexpr u8 kSubOasisSecondBeat = 5u;
inline constexpr u8 kSubOasisReturnCamp = 6u;
inline constexpr u8 kSubOasisFadeOut = 7u;
inline constexpr u8 kSubOasisShowMsg = 8u;
inline constexpr u8 kSubOasisClearFatigue = 9u;
inline constexpr u8 kSubOasisWarpRest = 10u;
inline constexpr u8 kSubOasisFadeIn = 11u;
inline constexpr u8 kSubOasisFinish = 12u;

inline constexpr u8 kVarOasisIntroDone = 8u;
inline constexpr u8 kVarOasisNorthCue = 0x0Au;
inline constexpr u8 kVarOasisSecondCue = 0x18u;
inline constexpr u8 kVarOasisCampCue = 0x1Bu;
inline constexpr u8 kVarOasisFadeCue = 0x24u;
inline constexpr u8 kRequestOasisRest = 6u;

inline constexpr u32 kFlagOasisIntro = 0x0Au;
inline constexpr u32 kFlagOasisSecond = 0x0Bu;
inline constexpr u32 kFlagOasisRestDone = 0x0Cu;

inline constexpr i32 kOasisEntryHalfX = 60;
inline constexpr i32 kOasisEntryHalfY = 55;
inline constexpr i32 kOasisIntroHalfX = 21;
inline constexpr i32 kOasisIntroTileY = 35;
inline constexpr i32 kOasisNorthHalfX = 60;
inline constexpr i32 kOasisNorthTileY = 13;
inline constexpr i32 kOasisSecondTileX = 26;
inline constexpr i32 kOasisSecondTileY = 25;
inline constexpr i32 kOasisCampTileX = 59;
inline constexpr i32 kOasisCampHalfY = 54;
inline constexpr i32 kOasisRestTileX = 60;
inline constexpr i32 kOasisRestTileY = 57;

struct OasisOps {
    void (*clear_nina_fatigue)(void* user){};
    void (*thread_wait_one)(void* user){};
};

void StepOasisLate(Host& h, const OasisOps& ops) noexcept;

void StepOasis(Host& h, const OasisOps& ops) noexcept;

} // namespace bof3::story::desert_lift
