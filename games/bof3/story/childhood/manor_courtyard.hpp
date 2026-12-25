#pragma once

// [bof3:mcneil_manor.courtyard] Source: SCENA02 (emi/scenario/scena02/00 :: Scene_CheckManorStep)
#include <bof3/systems/core/runtime.hpp>

namespace bof3::story::manor_courtyard {

inline constexpr u32 kMsgApproach = 10u;
inline constexpr u32 kMsgBoundary = 62u;

inline constexpr u8 kSubGatePartyA = 5u;
inline constexpr u8 kSubGateWaitA = 6u;
inline constexpr u8 kSubGatePartyB = 7u;
inline constexpr u8 kSubGateWaitB = 8u;
inline constexpr u8 kSubGateAltWarp = 20u;
inline constexpr u8 kSubCutChoice = 30u;
inline constexpr u8 kSubCutXaStart = 31u;
inline constexpr u8 kSubCutWaitXa = 32u;
inline constexpr u8 kSubCutFadeIn = 33u;
inline constexpr u8 kSubCutMsg = 34u;
inline constexpr u8 kSubCutDone = 35u;

inline constexpr u8 kVarCutProceed = 0x64u;
inline constexpr u8 kVarCutCancel = 0x65u;
inline constexpr u8 kVarApproachReady = 8u;
inline constexpr u8 kVarGateReady = 0x22u;
inline constexpr u8 kVarAltWarpReady = 0x1Eu;
inline constexpr u32 kFlagApproachDone = 4u;
inline constexpr u32 kFlagCourtyardOpen = 5u;
inline constexpr u32 kFlagGateCleared = 6u;
inline constexpr u16 kGameFlagApproachMask = 6u;
inline constexpr u16 kGameFlagGateXor = 0xB0u;
inline constexpr u16 kGameFlagAltXor = 0x80u;
inline constexpr i32 kSeqFadeLevel = 4;
inline constexpr i32 kSeqFadeTicks = 0x1E;
inline constexpr i32 kBgmApproach = 0x11;
inline constexpr i32 kCourtyardTileX = 0x31;
inline constexpr i32 kCourtyardTileY = 0x4B;
inline constexpr i32 kApproachTileX = 0x36;
inline constexpr i32 kApproachTileY = 0x50;
inline constexpr i32 kWallTileX = 44;
inline constexpr i32 kWallTileY = 67;
inline constexpr u8 kFullPartySize = 3u;
inline constexpr i32 kAltEntryFallback = 0x8B;

void CompleteCourtyardGate(Host& h, u16 flag_xor, bool set_request_type) noexcept;

void StepApproachCutscene(Host& h) noexcept;

void StepManorApproach(Host& h) noexcept;

void StepWallInfiltration(Host& h) noexcept;

void ShowBoundaryWarning(Host& h) noexcept;

} // namespace bof3::story::manor_courtyard
