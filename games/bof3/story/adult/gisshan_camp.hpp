#pragma once

// [bof3:adult_mine.gisshan] Source: SCENA07 / SCENA08 (emi/scenario/scena08/00 :: Scene_CheckAdultArrive)
#include <bof3/systems/core/runtime.hpp>

namespace bof3::story::gisshan_camp {

inline constexpr usize kVolcanoSpawnCount = 12u;

inline constexpr u8 kSubGisshanFade = 3u;
inline constexpr u8 kSubGisshanPillar = 4u;
inline constexpr u8 kSubGisshanCam = 5u;
inline constexpr u8 kSubGisshanCue12 = 6u;
inline constexpr u8 kSubGisshanCue13 = 7u;
inline constexpr u8 kSubGisshanRocks = 8u;
inline constexpr u8 kSubGisshanBgm = 9u;
inline constexpr u8 kSubGisshanStart = 10u;
inline constexpr u8 kSubGisshanBattle = 11u;
inline constexpr u8 kSubGisshanFinish = 12u;

inline constexpr u8 kVarGisshanCue9 = 9u;
inline constexpr u8 kVarGisshanCue10 = 0x0Au;
inline constexpr u8 kVarGisshanCue12 = 0x0Cu;
inline constexpr u8 kVarGisshanCue13 = 0x0Du;
inline constexpr u8 kVarGisshanCue14 = 0x0Eu;
inline constexpr u8 kVarGisshanCue15 = 0x0Fu;
inline constexpr u8 kVarGisshanCue18 = 0x12u;

inline constexpr i32 kGisshanTileX = 74;
inline constexpr i32 kGisshanTileY = 34;
inline constexpr i32 kEncounterGisshan = 0x1E;
inline constexpr u16 kVolcanoPillarWaitTicks = 140u;
inline constexpr i32 kCamAnglePillar = -0x33E;
inline constexpr u8 kCamLayerPillar = 0xA0u;
inline constexpr i32 kCamAngleRocks = -0x2AA;
inline constexpr u8 kCamLayerRocks = 0x90u;
inline constexpr u32 kSeVolcanoBurst = 5u;
inline constexpr i32 kBgmGisshan = 0x5E;
inline constexpr u32 kFlagGisshanCleared = 3u;
inline constexpr u32 kFlagUrkanCampDone = 7u;
inline constexpr u8 kPrevUrkanCamp = 0x4Du;
inline constexpr i32 kCampEntryX = 0x120000;
inline constexpr i32 kCampEntryY = 0x180000;
inline constexpr i32 kUrkanMapX = 0x350000;
inline constexpr i32 kUrkanMapY = 0x230000;

struct GisshanOps {
    void (*spawn_lead_indicator)(void* user, u8 slot){};
    void (*set_member0_param)(void* user, u8 slot){};
    u8 (*member0_param)(void* user){};
    u8 (*spawned_flags)(void* user, u8 slot){};
    void (*spawn_volcano_pillar)(void* user, u8 slot){};
    void (*spawn_camera_current_z)(void* user, u8 slot, i32 angle_x, u8 layer){};
    void (*spawn_volcano_rocks)(void* user, u16 timer){};
};

inline void StepGisshanBattleLate(Host& h, const GisshanOps& ops) noexcept {
    switch (h.cursor->sub_step) {
    case kSubGisshanCue12:
        if (h.vars->bytes[0] == kVarGisshanCue12) {
            h.cursor->sub_step = kSubGisshanCue13;
        }
        break;
    case kSubGisshanCue13:
        if (h.vars->bytes[0] == kVarGisshanCue13) {
            h.cursor->timer = 0u;
            h.cursor->sub_step = kSubGisshanRocks;
        }
        break;
    case kSubGisshanRocks:
        if (h.vars->bytes[0] == kVarGisshanCue14) {
            const u8 slot = h.find_free_spawned(h.user);
            if (slot != kSlotNone) {
                ops.spawn_camera_current_z(h.user, slot, kCamAngleRocks, kCamLayerRocks);
                h.cursor->sub_step = kSubGisshanBgm;
            }
        }
        ops.spawn_volcano_rocks(h.user, h.cursor->timer);
        h.cursor->timer = static_cast<u16>(h.cursor->timer + 1u);
        break;
    case kSubGisshanBgm:
        if (h.vars->bytes[0] == kVarGisshanCue15) {
            h.bgm_play(h.user, kBgmGisshan, static_cast<i32>(kBgmCueLevel), static_cast<i32>(kBgmCueShape));
            h.cursor->timer = 0u;
            h.cursor->sub_step = kSubGisshanStart;
            break;
        }
        ops.spawn_volcano_rocks(h.user, h.cursor->timer);
        h.cursor->timer = static_cast<u16>(h.cursor->timer + 1u);
        break;
    case kSubGisshanStart:
        if (h.vars->bytes[0] == kVarGisshanCue18) {
            h.battle_scripted(h.user, static_cast<i32>(kBattleGisshan));
            h.cursor->sub_step = kSubGisshanBattle;
        }
        break;
    case kSubGisshanFinish:
        h.set_flag(h.user, kFlagGisshanCleared);
        h.clear_script(h.user);
        h.vars->bytes[0] = 0u;
        ReturnToStart(h);
        break;
    default:
        break;
    }
}

inline void StepGisshanBattle(Host& h, const GisshanOps& ops) noexcept {
    switch (h.cursor->sub_step) {
    case 0u: {
        const u8 slot = h.find_free_spawned(h.user);
        ops.set_member0_param(h.user, slot);
        if (slot != kSlotNone) {
            ops.spawn_lead_indicator(h.user, slot);
            h.cursor->sub_step = 1u;
        }
        break;
    }
    case 1u:
        if ((ops.spawned_flags(h.user, ops.member0_param(h.user)) & kActorInUse) == 0u) {
            h.vars->bytes[0] = 1u;
            h.start_scroll(h.user, 0);
            h.cursor->sub_step = 2u;
        }
        break;
    case 2u:
        if (h.vars->bytes[0] == 2u) {
            h.battle_encounter(h.user, TileCoord(kGisshanTileX), TileCoord(kGisshanTileY), kEncounterGisshan);
            h.setup_party(h.user, 0);
            h.cursor->sub_step = kSubGisshanFade;
        }
        break;
    case kSubGisshanFade:
        if (h.vars->bytes[0] == kVarGisshanCue9) {
            h.bgm_fade_out(h.user, h.bgm_id(h.user), static_cast<i32>(kBgmCueLevel), static_cast<i32>(kBgmCueShape));
            h.cursor->sub_step = kSubGisshanPillar;
        }
        break;
    case kSubGisshanPillar:
        if (h.vars->bytes[0] == kVarGisshanCue10) {
            const u8 slot = h.find_free_spawned(h.user);
            if (slot != kSlotNone) {
                ops.spawn_volcano_pillar(h.user, slot);
                h.cursor->timer = kVolcanoPillarWaitTicks;
                h.cursor->sub_step = kSubGisshanCam;
            }
        }
        break;
    case kSubGisshanCam:
        if (h.cursor->timer == 0u) {
            const u8 slot = h.find_free_spawned(h.user);
            if (slot != kSlotNone) {
                ops.spawn_camera_current_z(h.user, slot, kCamAnglePillar, kCamLayerPillar);
                h.vars->bytes[0] = static_cast<u8>(h.vars->bytes[0] + 1u);
                h.play_se(h.user, AreaSe(kSeVolcanoBurst));
                h.cursor->sub_step = kSubGisshanCue12;
            }
        } else {
            h.cursor->timer = static_cast<u16>(h.cursor->timer - 1u);
        }
        break;
    default:
        StepGisshanBattleLate(h, ops);
        break;
    }
}

inline void StepUrkanCamp(Host& h) noexcept {
    switch (h.cursor->sub_step) {
    case 0u:
        h.area_change(h.user, static_cast<i32>(kAreaCampBeforeAngelTower), kCampEntryX, kCampEntryY, kFacingUp);
        h.set_prev_selection(h.user, kPrevUrkanCamp);
        h.cursor->sub_step = 1u;
        break;
    case 1u:
        if (h.window_busy(h.user) == 0u) {
            h.cursor->sub_step = 2u;
        }
        break;
    case 2u:
        if (h.vars->bytes[0] == kVarGisshanCue9) {
            h.set_flag(h.user, kFlagUrkanCampDone);
            h.area_change(h.user, static_cast<i32>(kAreaUrkanTapaWorldMap), kUrkanMapX, kUrkanMapY, kFacingRight);
            h.set_game_flags(h.user, static_cast<u16>(h.game_flags(h.user) & static_cast<u16>(~kFlagScrollLock)));
            h.clear_script(h.user);
            ReturnToStart(h);
        }
        break;
    default:
        break;
    }
}

} // namespace bof3::story::gisshan_camp
