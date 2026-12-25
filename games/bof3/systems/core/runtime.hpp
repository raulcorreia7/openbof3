#pragma once

#include <bof3/assets/schema/types.hpp>

#include <array>
#include <cstdint>

namespace bof3::domain::scenario {

// Portable fixed-point coordinate helpers (16.16 tile coordinates).
inline constexpr i32 kCoordShift = 16;
inline constexpr i32 kCoordHalf = 0x8000;
inline constexpr u8 kSlotNone = 0xFFu;

constexpr i32 TileCoord(i32 tile) noexcept {
    return tile * (1 << kCoordShift);
}

constexpr i32 TileHalfCoord(i32 half_tile) noexcept {
    return half_tile * kCoordHalf;
}

constexpr i32 CoordInt(i32 fixed_val) noexcept {
    return fixed_val >> kCoordShift;
}

// Area IDs matching the retail campaign layout.
inline constexpr u16 kAreaMcneil = 0u;
inline constexpr u16 kAreaCedarWoodsHouse = 5u;
inline constexpr u16 kAreaCedarWoodsBunyan = 8u;
inline constexpr u16 kAreaMcneilManorArea = 15u;
inline constexpr u16 kAreaMountGlaus = 23u;
inline constexpr u16 kAreaMcneilManorCourtyard = 26u;
inline constexpr u16 kAreaMcneilManor = 27u;
inline constexpr u16 kAreaMcneilManorRoof = 28u;
inline constexpr u16 kAreaWyndiaLower = 37u;
inline constexpr u16 kAreaWyndiaCastle = 39u;
inline constexpr u16 kAreaCampBeforeAngelTower = 53u;
inline constexpr u16 kAreaContestOuter = 78u;
inline constexpr u16 kAreaContestGarrFight = 80u;
inline constexpr u16 kAreaContestEmitaiFight = 81u;
inline constexpr u16 kAreaUrkanTapaWorldMap = 88u;
inline constexpr u16 kAreaHiddenFactoryHugeSlug = 119u;
inline constexpr u16 kAreaMomoTowerWorldMap = 65u;
inline constexpr u16 kAreaParch = 130u;
inline constexpr u16 kAreaZigBoat = 131u;
inline constexpr u16 kAreaDragnierSurface = 143u;
inline constexpr u16 kAreaCaerXhanLiftArea = 148u;
inline constexpr u16 kAreaCaerXhanLiftRide = 149u;
inline constexpr u16 kAreaOasis = 150u;
inline constexpr u16 kAreaZigBoatArrival = 156u;
inline constexpr u16 kAreaMyriaStationWorkers = 167u;
inline constexpr u16 kAreaFairyVillageDolphin = 175u;

// Encounter IDs matching scripted battle launches.
inline constexpr u32 kBattleNueMountGlaus = 2u;
inline constexpr u32 kBattleKassen = 9u;
inline constexpr u32 kBattleGaltel = 10u;
inline constexpr u32 kBattleDoksen = 11u;
inline constexpr u32 kBattleContestEmitai = 21u;
inline constexpr u32 kBattleContestGarr = 22u;
inline constexpr u32 kBattleGisshan = 30u;
inline constexpr u32 kBattleDragonZombie = 32u;
inline constexpr u32 kBattleWeretiger = 33u;
inline constexpr u32 kBattleShroom = 54u;

// Common flags, facing values, UI modes, and audio cues.
inline constexpr u16 kFlagScrollLock = 0x0008u;
inline constexpr u8 kAreaDrawAll = 0x1Fu;
inline constexpr u8 kAreaEntryLoad = 0x80u;
inline constexpr u8 kAreaEntryAlt = 0x08u;
inline constexpr u8 kActorInUse = 0x01u;
inline constexpr u16 kFrontendConfirm = 0x0002u;
inline constexpr u8 kEmiIndexMask = 0x7Fu;
inline constexpr u8 kGameModeShop = 7u;
inline constexpr u8 kPartyJoined = 0x01u;

inline constexpr u8 kCharRyuYoung = 0u;
inline constexpr u8 kCharRei = 4u;
inline constexpr u8 kCharRyuAdult = 7u;
inline constexpr u8 kCharNinaAdult = 8u;

inline constexpr u8 kRequestIdle = 0u;
inline constexpr u8 kRequestMessage = 2u;
inline constexpr u8 kRequestShisu = 8u;

inline constexpr u8 kUiFadeOut = 0u;
inline constexpr u8 kUiFadeIn = 1u;
inline constexpr u8 kUiSlowFadeOut = 4u;
inline constexpr u8 kUiSlowFadeIn = 5u;
inline constexpr u8 kUiLongFadeOut = 13u;
inline constexpr u8 kUiLongFadeIn = 14u;

inline constexpr u8 kFacingUpLeft = 0u;
inline constexpr u8 kFacingUp = 1u;
inline constexpr u8 kFacingUpRight = 2u;
inline constexpr u8 kFacingRight = 3u;
inline constexpr u8 kFacingDownRight = 4u;
inline constexpr u8 kFacingDown = 5u;
inline constexpr u8 kFacingDownLeft = 6u;
inline constexpr u8 kFacingLeft = 7u;

inline constexpr i32 kAngle45 = 0x200;
inline constexpr u32 kSoundBankArea = 2u;
inline constexpr u32 kBgmCueLevel = 0x64u;
inline constexpr u32 kBgmCueShape = 0x08u;
inline constexpr u32 kItemCategoryItem = 0u;
inline constexpr u32 kItemShalySeed = 35u;
inline constexpr u32 kItemVinegar = 36u;
inline constexpr u32 kItemHorseradish = 86u;
inline constexpr u32 kItemMackerel = 77u;
inline constexpr u32 kArchiveA108Se2 = 597u;
inline constexpr u16 kPadR1 = 0x0008u;
inline constexpr u16 kPadRUp = 0x0010u;

inline constexpr u32 kSoundBankShift = 8u;
inline constexpr usize kScriptVarCount = 4u;

constexpr u32 AreaSe(u32 index) noexcept {
    return (kSoundBankArea << kSoundBankShift) + index;
}

struct Cursor {
    i8 scenario_id{};
    u8 flags{};
    u8 mode{};
    u8 staged_actor_slot{};
    i8 step{};
    u8 sub_step{};
    u16 timer{};
};

struct ScriptVars {
    std::array<u8, kScriptVarCount> bytes{};

    void ClearExceptChoice() noexcept {
        for (usize i = 1u; i < kScriptVarCount; ++i) {
            bytes[i] = 0u;
        }
    }

    void ClearAll() noexcept { bytes = {}; }
};

struct SpawnCameraSpec {
    i32 angle_x{};
    i32 angle_y{};
    i32 angle_z{};
    u8 layer{};
};

struct Host {
    void* user{};
    Cursor* cursor{};
    ScriptVars* vars{};

    void (*setup_party)(void* user, i32 preset){};
    void (*run_scenario)(void* user, i32 id){};
    void (*scenario_dispatch)(void* user, i32 id){};
    void (*start_scroll)(void* user, i32 route){};
    void (*advance_scroll)(void* user, i32 value){};
    void (*battle_encounter)(void* user, i32 x, i32 y, i32 encounter){};
    void (*battle_scripted)(void* user, i32 scripted_id){};
    void (*area_change)(void* user, i32 area_id, i32 x, i32 y, i32 entry){};
    void (*clear_script)(void* user){};
    void (*set_script)(void* user){};
    void (*set_flag)(void* user, u32 bit){};
    void (*clear_flag)(void* user, u32 bit){};
    u8 (*test_flag)(void* user, u32 bit){};
    void (*set_ui_mode)(void* user, i32 mode){};
    void (*start_message)(void* user, u32 msg_id){};
    void (*play_se)(void* user, u32 se_id){};
    void (*bgm_play)(void* user, i32 id, i32 level, i32 shape){};
    void (*bgm_pause)(void* user, i32 id){};
    void (*bgm_resume)(void* user, i32 id){};
    void (*bgm_fade_out)(void* user, i32 id, i32 level, i32 shape){};
    void (*seq_fade_out)(void* user, i32 sep, i32 seq, i32 level, i32 ticks){};
    void (*seq_stop)(void* user, i32 sep, i32 seq){};
    void (*seq_play)(void* user, i32 sep, i32 seq, i32 level, i32 shape){};
    void (*xa_start)(void* user, i32 track, i32 mode){};
    u8 (*xa_idle)(void* user){};
    void (*rebuild_party)(void* user){};
    u8 (*find_free_spawned)(void* user){};
    void (*spawn_camera_actor)(void* user, u8 slot, const SpawnCameraSpec& spec){};
    void (*set_area_draw_flags)(void* user, u8 flags){};
    u8 (*window_busy)(void* user){};
    u8 (*game_request)(void* user){};
    void (*set_game_request)(void* user, u8 request){};
    u16 (*game_flags)(void* user){};
    void (*set_game_flags)(void* user, u16 flags){};
    void (*set_prev_selection)(void* user, u8 value){};
    void (*set_entry_mode)(void* user, u8 value){};
    void (*set_request_type)(void* user, u8 value){};
    u8 (*party_size)(void* user){};
    u8 (*lead_char_id)(void* user){};
    u8 (*emi_char_index)(void* user){};
    u8 (*bgm_id)(void* user){};
    u16 (*message_flags)(void* user){};
    u16 (*message_request)(void* user){};
};

inline void ReturnToStart(Host& h) noexcept {
    h.cursor->sub_step = 0u;
    h.cursor->step = 0;
}

inline void FinishScriptAndReset(Host& h, bool clear_all_vars) noexcept {
    if (clear_all_vars) {
        h.vars->ClearAll();
    } else {
        h.vars->ClearExceptChoice();
    }
    h.clear_script(h.user);
    ReturnToStart(h);
}

inline void WaitMessage(Host& h, u32 msg_id, u8 next_step) noexcept {
    h.start_message(h.user, msg_id);
    h.set_game_request(h.user, kRequestMessage);
    h.cursor->sub_step = next_step;
}

inline void ShowWarningStep(Host& h, u32 msg_id, i8 next_step) noexcept {
    if (h.cursor->sub_step == 0u) {
        h.start_message(h.user, msg_id);
        h.set_game_request(h.user, kRequestMessage);
        h.cursor->sub_step = 1u;
        return;
    }
    if (h.cursor->sub_step == 1u && h.game_request(h.user) != kRequestMessage) {
        h.clear_script(h.user);
        h.cursor->sub_step = 0u;
        h.cursor->step = next_step;
    }
}

} // namespace bof3::domain::scenario
