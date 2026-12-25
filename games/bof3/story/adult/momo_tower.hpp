#pragma once

// [bof3:adult_wyndia.factory] Source: SCENA09 (emi/scenario/scena09/00 :: Scene_Scenario9TestStepTrigger)
#include <bof3/systems/core/runtime.hpp>

namespace bof3::story::momo_tower {

inline constexpr u32 kMsgFactoryA = 75u;
inline constexpr u32 kMsgFactoryB = 76u;

inline constexpr u8 kSubFactoryBattle = 3u;
inline constexpr u8 kSubFactoryFadeOut = 4u;
inline constexpr u8 kSubFactoryWarp = 5u;
inline constexpr u8 kSubFactoryFadeIn = 6u;
inline constexpr u8 kSubFactoryWaitFade = 7u;
inline constexpr u8 kSubFactoryFinish = 8u;
inline constexpr u8 kSubFactoryPromptA = 20u;
inline constexpr u8 kSubFactoryPromptAWait = 21u;
inline constexpr u8 kSubFactoryPromptADone = 22u;
inline constexpr u8 kSubFactoryPromptB = 30u;
inline constexpr u8 kSubFactoryPromptBWait = 31u;
inline constexpr u8 kSubCampWaitXa = 3u;
inline constexpr u8 kSubCampDone = 4u;

inline constexpr u8 kFactorySkipFieldMode = 3u;
inline constexpr i32 kFactoryPresetStart = 5;
inline constexpr i32 kFactoryPresetSpawn = 6;
inline constexpr i32 kFactoryPresetPost = 9;
inline constexpr i32 kFactoryPresetPrompt = 8;
inline constexpr u8 kVarFactoryCue0A = 0x0Au;
inline constexpr u8 kVarFactoryCue0E = 0x0Eu;
inline constexpr u8 kVarFactoryCue19 = 0x19u;
inline constexpr u8 kVarFactoryCue25 = 0x25u;
inline constexpr u8 kVarFactoryCue28 = 0x28u;
inline constexpr u8 kVarFactoryCue32 = 0x32u;
inline constexpr i32 kFactoryEncounterCoord = 0xE8000;
inline constexpr i32 kEncounterShroom = 0x36;
inline constexpr i32 kFactoryWarpX = 0xA8000;
inline constexpr i32 kFactoryWarpY = 0xB0000;
inline constexpr u8 kPrevFactoryWarp = 0x61u;
inline constexpr u32 kSeFactoryFadeIn = 12u;
inline constexpr u32 kFlagFactoryCleared = 0x1Eu;
inline constexpr u32 kFlagFactoryPromptDone = 0x2Cu;

inline constexpr i32 kCampHalfX = 61;
inline constexpr i32 kCampTileY = 11;
inline constexpr u8 kVarCampXaCue = 0x0Fu;
inline constexpr i32 kTowerMapX = 41;
inline constexpr i32 kTowerMapY = 50;
inline constexpr u32 kFlagPlantCampDone = 0x2Eu;
inline constexpr u16 kGameFlagCampXor = 0x0Eu;

struct FactoryOps {
    u8 (*member2_field_mode)(void* user){};
    void (*spawn_slug_actor)(void* user, u8 slot){};
};

inline void StepFactoryPrompts(Host& h) noexcept {
    switch (h.cursor->sub_step) {
    case kSubFactoryPromptA:
        WaitMessage(h, kMsgFactoryA, kSubFactoryPromptAWait);
        break;
    case kSubFactoryPromptAWait:
        if (h.game_request(h.user) == kRequestMessage) {
            break;
        }
        if (h.vars->bytes[0] != kVarFactoryCue0A) {
            h.clear_script(h.user);
            ReturnToStart(h);
            break;
        }
        h.setup_party(h.user, kFactoryPresetPrompt);
        h.cursor->sub_step = kSubFactoryPromptADone;
        break;
    case kSubFactoryPromptADone:
        if (h.vars->bytes[0] == kVarFactoryCue19) {
            h.set_flag(h.user, kFlagFactoryPromptDone);
            h.clear_script(h.user);
            ReturnToStart(h);
        }
        break;
    case kSubFactoryPromptB:
        WaitMessage(h, kMsgFactoryB, kSubFactoryPromptBWait);
        break;
    case kSubFactoryPromptBWait:
        if (h.game_request(h.user) != kRequestMessage) {
            h.clear_script(h.user);
            ReturnToStart(h);
        }
        break;
    default:
        break;
    }
}

inline void StepFactoryBossExit(Host& h) noexcept {
    switch (h.cursor->sub_step) {
    case kSubFactoryWarp:
        if (h.window_busy(h.user) == 0u) {
            h.set_area_draw_flags(h.user, 0u);
            h.cursor->sub_step = kSubFactoryFadeIn;
            h.set_flag(h.user, kFlagFactoryCleared);
            h.area_change(h.user, static_cast<i32>(kAreaHiddenFactoryHugeSlug), kFactoryWarpX, kFactoryWarpY,
                          kAreaEntryLoad | kFacingLeft);
            h.set_prev_selection(h.user, kPrevFactoryWarp);
        }
        break;
    case kSubFactoryFadeIn:
        if (h.vars->bytes[0] == 1u) {
            h.set_ui_mode(h.user, kUiSlowFadeIn);
            h.set_area_draw_flags(h.user, kAreaDrawAll);
            h.play_se(h.user, AreaSe(kSeFactoryFadeIn));
            h.cursor->sub_step = kSubFactoryWaitFade;
        }
        break;
    case kSubFactoryWaitFade:
        if (h.window_busy(h.user) == 0u) {
            h.vars->bytes[0] = 2u;
            h.cursor->sub_step = kSubFactoryFinish;
        }
        break;
    case kSubFactoryFinish:
        if (h.vars->bytes[0] == kVarFactoryCue0E) {
            h.set_game_flags(h.user, static_cast<u16>(h.game_flags(h.user) ^ kFlagScrollLock));
            h.clear_script(h.user);
            ReturnToStart(h);
        }
        break;
    default:
        StepFactoryPrompts(h);
        break;
    }
}

inline void StepFactoryBoss(Host& h, const FactoryOps& ops) noexcept {
    switch (h.cursor->sub_step) {
    case 0u:
        if (ops.member2_field_mode(h.user) != kFactorySkipFieldMode) {
            h.set_game_flags(h.user, static_cast<u16>(h.game_flags(h.user) | kFlagScrollLock));
            h.setup_party(h.user, kFactoryPresetStart);
            h.start_scroll(h.user, 1);
            h.cursor->sub_step = 1u;
        }
        break;
    case 1u:
        if (h.vars->bytes[0] == 2u) {
            h.setup_party(h.user, kFactoryPresetSpawn);
            h.cursor->sub_step = 2u;
        }
        break;
    case 2u:
        if (h.vars->bytes[0] == kVarFactoryCue25) {
            const u8 slot = h.find_free_spawned(h.user);
            if (slot != kSlotNone) {
                ops.spawn_slug_actor(h.user, slot);
            }
            h.cursor->sub_step = kSubFactoryBattle;
        }
        break;
    case kSubFactoryBattle:
        if (h.vars->bytes[0] == kVarFactoryCue28) {
            h.battle_encounter(h.user, kFactoryEncounterCoord, kFactoryEncounterCoord, kEncounterShroom);
            h.battle_scripted(h.user, static_cast<i32>(kBattleShroom));
            h.cursor->sub_step = kSubFactoryFadeOut;
        }
        break;
    case kSubFactoryFadeOut:
        if (h.vars->bytes[0] == kVarFactoryCue32) {
            h.vars->bytes[0] = 0u;
            h.setup_party(h.user, kFactoryPresetPost);
            h.set_ui_mode(h.user, kUiSlowFadeOut);
            h.cursor->sub_step = kSubFactoryWarp;
        }
        break;
    default:
        StepFactoryBossExit(h);
        break;
    }
}

inline void StepPlantCamp(Host& h) noexcept {
    switch (h.cursor->sub_step) {
    case 0u:
        h.cursor->sub_step = 1u;
        h.area_change(h.user, static_cast<i32>(kAreaCampBeforeAngelTower), TileHalfCoord(kCampHalfX),
                      TileCoord(kCampTileY), kAreaEntryLoad | kFacingDown);
        break;
    case 1u:
        if (h.vars->bytes[0] == kVarCampXaCue) {
            h.set_ui_mode(h.user, kUiLongFadeOut);
            h.rebuild_party(h.user);
            h.xa_start(h.user, 0, 1);
            h.cursor->sub_step = 2u;
        }
        break;
    case 2u:
        if (h.window_busy(h.user) == 0u) {
            h.set_area_draw_flags(h.user, 0u);
            if (h.xa_idle(h.user) != 0u) {
                h.cursor->sub_step = kSubCampWaitXa;
            }
        }
        break;
    case kSubCampWaitXa:
        h.cursor->sub_step = kSubCampDone;
        h.area_change(h.user, static_cast<i32>(kAreaMomoTowerWorldMap), TileCoord(kTowerMapX), TileCoord(kTowerMapY),
                      kFacingDownRight);
        break;
    case kSubCampDone:
        h.set_flag(h.user, kFlagPlantCampDone);
        h.set_area_draw_flags(h.user, kAreaDrawAll);
        h.set_game_flags(h.user, static_cast<u16>(h.game_flags(h.user) ^ kGameFlagCampXor));
        h.clear_script(h.user);
        h.vars->bytes[0] = 0u;
        ReturnToStart(h);
        break;
    default:
        break;
    }
}

} // namespace bof3::story::momo_tower
