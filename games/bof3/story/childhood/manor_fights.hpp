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

inline void StepManorFight(Host& h) noexcept {
    switch (h.cursor->sub_step) {
    case 0u:
        h.set_game_flags(h.user, static_cast<u16>(h.game_flags(h.user) | kFlagScrollLock));
        h.setup_party(h.user, kManorPresetInit);
        h.start_scroll(h.user, 1);
        h.cursor->sub_step = 1u;
        break;
    case 1u:
        if (h.vars->bytes[0] == kVarManorCue15) {
            h.setup_party(h.user, kManorPresetMid);
            h.cursor->sub_step = 2u;
        }
        break;
    case 2u:
        if (h.vars->bytes[0] == kVarManorCue1F) {
            h.battle_encounter(h.user, TileCoord(kManorEncounterX), TileCoord(kManorEncounterY), kEncounterKassen);
            h.battle_scripted(h.user, static_cast<i32>(kBattleKassen));
            h.cursor->sub_step = kSubFightStep3;
        }
        break;
    case kSubFightStep3:
        if (h.vars->bytes[0] == kVarManorCue20) {
            h.setup_party(h.user, kManorPresetEnd);
            h.cursor->sub_step = kSubFightStep4;
        }
        break;
    case kSubFightStep4:
        if (h.vars->bytes[0] == kVarManorCue25) {
            h.set_flag(h.user, kFlagKassenCleared);
            h.set_game_flags(h.user, static_cast<u16>(h.game_flags(h.user) ^ kFlagScrollLock));
            h.clear_script(h.user);
            h.cursor->sub_step = 0u;
            h.cursor->step = 0;
        }
        break;
    default:
        break;
    }
}

inline bool SpawnGalleryCamera(Host& h, const GalleryOps& ops, i32 angle_x, i32 angle_z) noexcept {
    const u8 slot = h.find_free_spawned(h.user);
    if (slot == kSlotNone) {
        return false;
    }
    const SpawnCameraSpec spec{
        .angle_x = angle_x,
        .angle_y = ops.camera_angle_y(h.user),
        .angle_z = angle_z,
        .layer = kGalleryCamLayer,
    };
    h.spawn_camera_actor(h.user, slot, spec);
    return true;
}

inline void StepGalleryFight(Host& h, const GalleryOps& ops) noexcept {
    switch (h.cursor->sub_step) {
    case 0u:
        h.setup_party(h.user, kGalleryPresetStart);
        h.start_scroll(h.user, 2);
        h.cursor->sub_step = 1u;
        break;
    case 1u:
        if (h.vars->bytes[0] == kVarGalleryCue2B) {
            h.battle_encounter(h.user, TileCoord(kGalleryEncounterX), TileCoord(kGalleryEncounterY), kEncounterGaltel);
            h.cursor->sub_step = 2u;
        }
        break;
    case 2u:
        if (SpawnGalleryCamera(h, ops, kGalleryCam1AngleX, kGalleryCam1AngleZ)) {
            h.cursor->sub_step = kSubFightStep3;
        }
        break;
    case kSubFightStep3:
        if (h.vars->bytes[0] == kVarGalleryCue2F) {
            h.battle_scripted(h.user, static_cast<i32>(kBattleGaltel));
            h.cursor->sub_step = kSubFightStep4;
        }
        break;
    case kSubFightStep4:
        if (h.vars->bytes[0] == kVarGalleryCue30) {
            h.setup_party(h.user, kGalleryPresetEnd);
            h.cursor->sub_step = kSubFightStep5;
        }
        break;
    case kSubFightStep5:
        if (SpawnGalleryCamera(h, ops, kGalleryCam2AngleX, kAngle45)) {
            h.cursor->sub_step = kSubFightStep6;
        }
        break;
    case kSubFightStep6:
        if (h.vars->bytes[0] == kVarGalleryCue31) {
            h.set_flag(h.user, kFlagGigoCleared);
            h.set_flag(h.user, kFlagGalleryCleared);
            FinishScriptAndReset(h, false);
        }
        break;
    default:
        break;
    }
}

inline void RequestUpperReturn(Host& h, i32 y_tile) noexcept {
    const i32 entry =
        kAreaEntryLoad | kAreaEntryAlt | (h.lead_char_id(h.user) == kCharRyuYoung ? kFacingUpRight : kFacingRight);
    const i32 x_tile = y_tile == kUpperReturnTileY26 ? kUpperReturnTileX59 : kUpperReturnTileX60;
    h.area_change(h.user, static_cast<i32>(kAreaMcneilManor), TileCoord(x_tile), TileCoord(y_tile), entry);
}

inline void StepUpperFightLate(Host& h) noexcept {
    switch (h.cursor->sub_step) {
    case kSubFightStep5:
        if (h.vars->bytes[0] == kVarUpperCue44) {
            h.setup_party(h.user, h.lead_char_id(h.user) == kCharRyuYoung ? kUpperPostPresetRyu : kUpperPostPresetAlt);
            h.cursor->sub_step = kSubFightStep6;
        }
        break;
    case kSubFightStep6:
        if (h.vars->bytes[0] == kVarUpperCue46) {
            h.vars->bytes[2] = 1u;
            h.cursor->sub_step = kSubFightStep7;
            RequestUpperReturn(h, kUpperReturnTileY26);
            h.set_prev_selection(h.user, kPrevUpperReturn);
        }
        break;
    case kSubFightStep7:
        h.start_scroll(h.user, kUpperExitScrollRoute);
        h.cursor->sub_step = kSubFightStep8;
        break;
    case kSubFightStep8:
        if (h.vars->bytes[0] == kVarUpperCue4B) {
            h.set_flag(h.user, kFlagUpperCleared);
            h.vars->bytes[2] = 1u;
            h.cursor->sub_step = kSubFightStep10;
            RequestUpperReturn(h, kUpperReturnTileY72);
        }
        break;
    case kSubFightStep10:
        h.clear_script(h.user);
        h.cursor->sub_step = 0u;
        h.cursor->step = 0;
        break;
    default:
        break;
    }
}

inline void StepUpperFight(Host& h) noexcept {
    switch (h.cursor->sub_step) {
    case 0u:
        h.setup_party(h.user, h.lead_char_id(h.user) == kCharRyuYoung ? kUpperPresetRyu : kUpperPresetAlt);
        h.cursor->sub_step = 1u;
        break;
    case 1u:
        if (h.vars->bytes[0] == kVarUpperCue3E) {
            h.start_scroll(h.user, kUpperScrollRoute);
            h.cursor->sub_step = 2u;
        }
        break;
    case 2u:
        if (h.vars->bytes[0] == kVarUpperCue41) {
            h.play_se(h.user, AreaSe(kSeUpperCue));
            h.cursor->sub_step = kSubFightStep3;
        }
        break;
    case kSubFightStep3:
        if (h.vars->bytes[0] == kVarUpperCue42) {
            h.set_flag(h.user, kFlagUpperIntro);
            h.battle_encounter(h.user, TileCoord(kUpperReturnTileX59), TileHalfCoord(kUpperReturnTileY72),
                               kEncounterDoksen);
            h.cursor->sub_step = kSubFightStep4;
        }
        break;
    case kSubFightStep4:
        if (h.vars->bytes[0] == kVarUpperCue43) {
            h.battle_scripted(h.user, static_cast<i32>(kBattleDoksen));
            h.cursor->sub_step = kSubFightStep5;
        }
        break;
    default:
        StepUpperFightLate(h);
        break;
    }
}

} // namespace bof3::story::manor_fights
