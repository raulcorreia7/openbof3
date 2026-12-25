#pragma once

// [bof3:mcneil_manor.infiltration] Source: SCENA02 (emi/scenario/scena02/00 :: Scene_CheckManorStep)
#include <bof3/story/childhood/manor_roof.hpp>
#include <bof3/systems/core/runtime.hpp>

#include <array>

namespace bof3::story::manor_infiltration {

inline constexpr u32 kMsgCourtyardRetreat = 48u;
inline constexpr u32 kMsgGuardCapture = 22u;

inline constexpr u32 kFlagManorResetBase = 0x24u;
inline constexpr u32 kFlagManorResetGate = 7u;
inline constexpr u32 kFlagManorResetSet = 0x34u;
inline constexpr auto kManorClearGroupA = std::to_array<u32>({0x2Bu, 0x2Cu, 0x3Eu});
inline constexpr std::array<u32, 4> kManorClearGroupB{0x35u, 9u, 0x0Au, 0x0Bu};

inline constexpr u8 kSubCutXaWait = 3u;
inline constexpr u8 kSubCutWarp = 4u;
inline constexpr u8 kSubCutEnd = 5u;
inline constexpr u8 kSubCutLateStart = 10u;
inline constexpr u8 kSubCutLateWarp = 0x0Bu;
inline constexpr u8 kSubCutLateConfirm = 0x0Cu;
inline constexpr u8 kSubRetreatFinish = 3u;
inline constexpr u8 kSubRetreatAlt = 5u;
inline constexpr u8 kSubCaptureFinish = 4u;
inline constexpr u8 kSubCaptureMsg = 3u;

inline constexpr u8 kVarCutEnter = 5u;
inline constexpr u8 kVarCutCancel = 6u;
inline constexpr u8 kVarRetreatYes = 0xBEu;
inline constexpr u8 kVarRetreatNo = 0xBFu;
inline constexpr u8 kVarCaptureReady = 0x21u;
inline constexpr u8 kVar2CutWarp = 4u;
inline constexpr u8 kVar2CaptureInit = 5u;

inline constexpr u32 kFlagCutLateStart = 0x18u;
inline constexpr u32 kFlagRetreatAltVar = 0x3Au;
inline constexpr i32 kCutLatePreset = 0x11;
inline constexpr i32 kSeqFadeLevel = 4;
inline constexpr i32 kSeqFadeTicks = 0x1E;
inline constexpr i32 kCutLateTileX = 0x5C;
inline constexpr i32 kCutLateTileY = 0x48;
inline constexpr i32 kCutLateEntry = 0x93;
inline constexpr i32 kCutEntryTileX = 0x5E;
inline constexpr i32 kCutEntryTileY = 0x49;
inline constexpr i32 kCutEntryRyu = 0x8C;
inline constexpr i32 kCutEntryOther = 0x8D;
inline constexpr i32 kCutEntryFull = 0x8E;
inline constexpr u8 kFullPartySize = 3u;
inline constexpr i32 kBgmCutscene = 0x21;
inline constexpr i32 kRetreatX = 0x110000;
inline constexpr i32 kRetreatY = 0x3E0000;
inline constexpr i32 kRetreatEntry = 0x88;
inline constexpr u8 kPrevManorArea = 0x11u;
inline constexpr u16 kGameFlagManorReturn = 0x80u;
inline constexpr i32 kCapturePreset = 6;
inline constexpr i32 kCaptureTileX = 38;
inline constexpr i32 kCaptureTileY = 25;

void ClearManorAreaFlags(Host& h) noexcept;

void StepManorCutsceneLate(Host& h) noexcept;

void StepManorCutsceneEntry(Host& h) noexcept;

void StepManorCutscene(Host& h) noexcept;

void StepCourtyardRetreat(Host& h) noexcept;

void StepGuardCapture(Host& h) noexcept;

} // namespace bof3::story::manor_infiltration
