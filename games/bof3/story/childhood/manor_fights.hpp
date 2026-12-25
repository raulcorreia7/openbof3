#pragma once

// [bof3:mcneil_manor.fights] Source: SCENA02 / BOSS012 (emi/scenario/scena02/00 :: Boss012_Amalgam)
#include <bof3/systems/core/runtime.hpp>

namespace bof3::story::manor_fights {

inline constexpr u8 kSubFightStep3 = 3u;
inline constexpr u8 kSubFightStep4 = 4u;
inline constexpr u8 kSubFightStep5 = 5u;
inline constexpr u8 kSubFightStep6 = 6u;
inline constexpr u8 kSubFightStep7 = 7u;
inline constexpr u8 kSubFightStep8 = 8u;
inline constexpr u8 kSubFightStep10 = 10u;

inline constexpr i32 kManorPresetInit = 26;
inline constexpr i32 kManorPresetMid = 5;
inline constexpr i32 kManorPresetEnd = 21;
inline constexpr i32 kManorEncounterX = 5;
inline constexpr i32 kManorEncounterY = 55;
inline constexpr i32 kEncounterKassen = 9;
inline constexpr u8 kVarManorCue15 = 0x15u;
inline constexpr u8 kVarManorCue1F = 0x1Fu;
inline constexpr u8 kVarManorCue20 = 0x20u;
inline constexpr u8 kVarManorCue25 = 0x25u;
inline constexpr u32 kFlagKassenCleared = 0x11u;

inline constexpr u8 kGalleryCamLayer = 0x14u;
inline constexpr i32 kGalleryPresetStart = 6;
inline constexpr i32 kGalleryEncounterX = 0x10;
inline constexpr i32 kGalleryEncounterY = 7;
inline constexpr i32 kEncounterGaltel = 0x0A;
inline constexpr i32 kGalleryCam1AngleX = -0x2BA;
inline constexpr i32 kGalleryCam1AngleZ = 0x260;
inline constexpr i32 kGalleryCam2AngleX = -0x2AA;
inline constexpr i32 kGalleryPresetEnd = 0x16;
inline constexpr u8 kVarGalleryCue2B = 0x2Bu;
inline constexpr u8 kVarGalleryCue2F = 0x2Fu;
inline constexpr u8 kVarGalleryCue30 = 0x30u;
inline constexpr u8 kVarGalleryCue31 = 0x31u;
inline constexpr u32 kFlagGigoCleared = 0x12u;
inline constexpr u32 kFlagGalleryCleared = 0x13u;

inline constexpr i32 kUpperReturnTileY26 = 26;
inline constexpr i32 kUpperReturnTileX59 = 59;
inline constexpr i32 kUpperReturnTileX60 = 60;
inline constexpr i32 kUpperReturnTileY72 = 72;
inline constexpr i32 kUpperPresetRyu = 8;
inline constexpr i32 kUpperPresetAlt = 9;
inline constexpr i32 kUpperPostPresetRyu = 23;
inline constexpr i32 kUpperPostPresetAlt = 24;
inline constexpr i32 kUpperScrollRoute = 3;
inline constexpr i32 kUpperExitScrollRoute = 4;
inline constexpr u32 kSeUpperCue = 4u;
inline constexpr u32 kFlagUpperIntro = 0x17u;
inline constexpr u32 kFlagUpperCleared = 0x14u;
inline constexpr i32 kEncounterDoksen = 0x0B;
inline constexpr u8 kPrevUpperReturn = 0x22u;
inline constexpr u8 kVarUpperCue3E = 0x3Eu;
inline constexpr u8 kVarUpperCue41 = 0x41u;
inline constexpr u8 kVarUpperCue42 = 0x42u;
inline constexpr u8 kVarUpperCue43 = 0x43u;
inline constexpr u8 kVarUpperCue44 = 0x44u;
inline constexpr u8 kVarUpperCue46 = 0x46u;
inline constexpr u8 kVarUpperCue4B = 0x4Bu;

struct GalleryOps {
    i16 (*camera_angle_y)(void* user){};
};

void StepManorFight(Host& h) noexcept;

bool SpawnGalleryCamera(Host& h, const GalleryOps& ops, i32 angle_x, i32 angle_z) noexcept;

void StepGalleryFight(Host& h, const GalleryOps& ops) noexcept;

void RequestUpperReturn(Host& h, i32 y_tile) noexcept;

void StepUpperFightLate(Host& h) noexcept;

void StepUpperFight(Host& h) noexcept;

} // namespace bof3::story::manor_fights
