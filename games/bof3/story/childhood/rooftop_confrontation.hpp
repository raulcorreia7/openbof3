#pragma once

// [bof3:mcneil_manor.rooftop] Source: SCENA02 / BOSS013 (emi/scenario/scena02/00 :: Boss013_BalioSunder)
#include <bof3/systems/core/runtime.hpp>

namespace bof3::story::rooftop_confrontation {

inline constexpr u32 kMsgEscape = 19u;

inline constexpr u8 kSubRoofWaitFirst = 3u;
inline constexpr u8 kSubRoofTurnBack = 4u;
inline constexpr u8 kSubRoofWaitSecond = 5u;
inline constexpr u8 kSubEscapeStart = 6u;
inline constexpr u8 kSubEscapeWarp = 14u;
inline constexpr u8 kSubEscapeXa = 15u;
inline constexpr u8 kSubEscapeDelay = 16u;
inline constexpr u8 kSubEscapeFadeIn = 17u;
inline constexpr u8 kSubEscapeBgm = 18u;
inline constexpr u8 kSubEscapeDone = 19u;
inline constexpr u8 kSubNueScroll = 55u;
inline constexpr u8 kSubNueEncounter = 56u;
inline constexpr u8 kSubNueScripted = 57u;
inline constexpr u8 kSubNueClearFlag = 58u;
inline constexpr u8 kSubNueSignal = 59u;
inline constexpr u8 kSubNueFinish = 60u;

inline constexpr u8 kVarRoofCue3 = 3u;
inline constexpr u8 kVarRoofCue5 = 5u;
inline constexpr u8 kVarRoofCue6 = 6u;
inline constexpr u8 kVarRoofCue8 = 8u;
inline constexpr u8 kVarRoofCue15 = 15u;
inline constexpr u8 kVarEscapeCue0B = 0x0Bu;
inline constexpr u8 kVarEscapeCue12 = 0x12u;
inline constexpr u8 kVarEscapeCue14 = 0x14u;
inline constexpr u8 kVarNueCue1F = 0x1Fu;
inline constexpr u8 kVarNueCue20 = 0x20u;
inline constexpr u8 kVarNueCue23 = 0x23u;
inline constexpr u8 kVarNueCue24 = 0x24u;
inline constexpr u8 kVarNueCue40 = 40u;
inline constexpr u8 kVar2EscapeMount = 3u;
inline constexpr u8 kVar2EscapeCliff = 4u;
inline constexpr u8 kVar2EscapeEnd = 7u;
inline constexpr i8 kStepPostEscape = 8;

inline constexpr i32 kRoofTriggerMinX = 0x1B;
inline constexpr i32 kRoofTriggerMaxX = 0x1C;
inline constexpr i32 kRoofTriggerMaxY = 0x24;
inline constexpr i32 kRoofPresetStart = 6;
inline constexpr i32 kRoofCamTargetLeft = -0x5A;
inline constexpr i32 kRoofCamTargetRight = -0x3C;
inline constexpr u16 kRoofShortWaitTicks = 110u;
inline constexpr u16 kRoofLongWaitTicks = 180u;
inline constexpr u16 kEscapeDelayTicks = 120u;
inline constexpr u32 kSeRoofImpact = 7u;
inline constexpr u32 kSeEscapeLanding = 4u;
inline constexpr u32 kFlagEscapeStarted = 9u;
inline constexpr u32 kFlagNueCleared = 10u;
inline constexpr i32 kMountWarpTileX = 0x48;
inline constexpr i32 kMountWarpTileY = 6;
inline constexpr i32 kCliffWarpTileX = 0x4B;
inline constexpr i32 kCliffWarpTileY = 5;
inline constexpr i32 kCliffEntryFlags = 0x88;
inline constexpr i32 kBgmEscape = 0x1D;
inline constexpr u16 kGameFlagEscape = 0x80u;
inline constexpr i32 kNueTileX = 30;
inline constexpr i32 kNueTileY = 26;

struct RooftopOps {
    i32 (*lead_tile_x)(void* user){};
    i32 (*lead_tile_y)(void* user){};
    void (*init_voice23)(void* user){};
    void (*set_scene_mode)(void* user, u8 mode){};
    i32 (*camera_turn_x)(void* user, i32 target, i32 step){};
};

void StepEscapeSequence(Host& h) noexcept;

void StepNueBattle(Host& h) noexcept;

void StepRooftopWait(Host& h, const RooftopOps& ops) noexcept;

void StepRooftopOpening(Host& h, const RooftopOps& ops) noexcept;

void StepRooftopConfrontation(Host& h, const RooftopOps& ops) noexcept;

} // namespace bof3::story::rooftop_confrontation
