#include "scena09_ogre_road.hpp"

namespace bof3::story::early_adult {
namespace {

using namespace domain::scenario;

constexpr u32 kFlagBitMask = 63u;
constexpr u8 kWalkFlagsMask = 7u;
constexpr u8 kSubPlantWaitCam = 3u;
constexpr u8 kSubPlantXa = 5u;
constexpr u8 kSubPlantWaitXa = 6u;
constexpr u8 kSubPlantDone = 7u;
constexpr u8 kSubPlantTalk = 10u;
constexpr u8 kSubPlantTalkDone = 11u;
constexpr u8 kSubConsole1 = 20u;
constexpr u8 kSubConsole1Done = 21u;
constexpr u8 kSubConsole2 = 30u;
constexpr u8 kSubConsole2Done = 31u;
constexpr u8 kSubConsole4 = 40u;
constexpr u8 kSubConsole4Done = 41u;
constexpr u8 kSubConsole6 = 50u;
constexpr u8 kSubConsole6Done = 51u;
constexpr u8 kSubSlugIntro = 15u;
constexpr u8 kSubSlugIntroDone = 16u;
constexpr u8 kSubSlugPower = 20u;
constexpr u8 kSubSlugPowerDone = 21u;
constexpr u8 kSubSlugWarp = 30u;
constexpr u8 kSubSlugSetup = 31u;
constexpr u8 kSubSlugBattle = 32u;
constexpr u8 kSubSlugAfter = 33u;
constexpr u8 kSubSlugMsg = 34u;
constexpr u8 kSubSlugWaitCam = 39u;
constexpr u8 kSubSlugDone = 40u;
constexpr u8 kSubTowerDelay = 3u;
constexpr u8 kSubTowerCam2 = 4u;
constexpr u8 kSubTowerWait = 5u;
constexpr u8 kSubTowerCam3 = 6u;
constexpr u8 kSubTowerFinish = 7u;
constexpr u8 kSubWyndiaLowerDone = 12u;
constexpr u8 kSubWyndiaCastlePrompt = 20u;
constexpr u8 kSubWyndiaCastleWarp = 21u;
constexpr u8 kSubWyndiaCastleDone = 22u;
constexpr u8 kSubWyndiaTeleporter = 100u;
constexpr u8 kSubWyndiaDurandal = 130u;
constexpr u8 kSubWyndiaWorld = 140u;

constexpr u8 kVarPlantCue11 = 0x11u;
constexpr u8 kVarPlantCue12 = 0x12u;
constexpr u8 kVarPlantTalkCue = 0x0Bu;
constexpr u8 kVarSlugAfterCue = 6u;
constexpr u8 kVarTowerInit = 0x20u;
constexpr u8 kVarTowerCue25 = 0x25u;
constexpr u8 kVarTowerCue26 = 0x26u;
constexpr u8 kVarTowerCue28 = 0x28u;
constexpr u8 kVarTowerCue29 = 0x29u;
constexpr u8 kVarWyndiaCue19 = 0x19u;
constexpr u8 kVarWyndiaCue4 = 4u;
constexpr u8 kVarWyndiaCue0F = 0x0Fu;

constexpr i32 kBgmPlant = 0x10;
constexpr i32 kSeqFadeLevel = 4;
constexpr i32 kSeqFadeTicks = 0x1E;
constexpr i32 kXaPlant = 3;
constexpr i32 kPresetPlant = 5;
constexpr i32 kPresetConsole1 = 3;
constexpr i32 kPresetConsole2 = 8;
constexpr i32 kPresetConsole4 = 0x0A;
constexpr i32 kPresetConsole6 = 0x0C;
constexpr i32 kPresetSlugDone = 4;
constexpr i32 kScenarioWyndiaLower = 9;
constexpr i32 kPlantTalkX = 0x3F8000;
constexpr i32 kPlantTalkY = 0x140000;
constexpr i32 kPlantArrivedX = 0x540000;
constexpr i32 kPlantArrivedY = 0x640000;
constexpr i32 kConsole1X = 0x560000;
constexpr i32 kConsole1Y = 0x2E0000;
constexpr i32 kConsole2X = 0x70000;
constexpr i32 kConsole2Y = 0x118000;
constexpr i32 kConsole4X = 0x88000;
constexpr i32 kConsole4Y = 0x78000;
constexpr i32 kConsole6X = 0x78000;
constexpr i32 kConsole6Y = 0x38000;
constexpr i32 kSlugEncounterHalfX = 35;
constexpr i32 kSlugHalfY = 105;
constexpr i32 kSlugWarpHalfX = 19;
constexpr i32 kEncounterHugeSlug = 0x35;
constexpr u32 kSeSlugPower = 6u;
constexpr u32 kSeSlugSetup = 7u;
constexpr u8 kSceneModeSlug = 3u;

constexpr i32 kTowerCam1X = -0x3C8;
constexpr i32 kTowerCam1Z = 0xF8;
constexpr u8 kTowerCam1Layer = 0x30u;
constexpr u8 kActorTower = 0x2Bu;
constexpr u16 kTowerTimer95 = 95u;
constexpr u16 kTowerTimer120 = 120u;
constexpr i32 kTowerCam2Z = -0x144;
constexpr u8 kTowerCam2Layer = 0x28u;
constexpr u8 kTowerCam3Layer = 0x20u;
constexpr i32 kTowerCam4X = -0x2AA;

constexpr u32 kFlagScenario2Basement = 0x3Eu;
constexpr u32 kEventDurandal = 0x40u;
constexpr u32 kEventWyndiaWorld = 0x33u;
constexpr u32 kFlagWyndiaWorldA = 0x22u;
constexpr u32 kFlagWyndiaWorldB = 0x23u;
constexpr i32 kTeleporterTileX = 76;
constexpr i32 kTeleporterHalfY = 51;
constexpr i32 kDurandalTileX = 72;
constexpr i32 kDurandalTileY = 42;
constexpr i32 kWyndiaMapTileX = 35;
constexpr i32 kWyndiaMapTileY = 36;
constexpr i32 kWyndiaLowerTileX = 32;
constexpr i32 kWyndiaLowerTileY = 52;
constexpr i32 kWyndiaCastleTileX = 21;
constexpr i32 kWyndiaCastleTileY = 40;
constexpr i32 kWyndiaCastleEntry = 0x88;

constexpr u8 kConsoleSubWarn1 = 2u;
constexpr u8 kConsoleSubWarn2 = 3u;
constexpr u8 kConsoleSubDone = 5u;
constexpr u8 kConsoleSubLocked = 6u;
constexpr u8 kConsoleSubReady = 7u;
constexpr u8 kConsoleIndexMax = 3u;
constexpr u8 kTerminalCount = 5u;
constexpr u8 kDoorModeUpper = 2u;
constexpr u8 kDoorModeLower = 3u;
constexpr u8 kReiLockNoReiSub = 0x34u;
constexpr u8 kReiLockSub = 0x32u;

[[nodiscard]] bool HasFlag(u64 flags, u32 bit) noexcept {
    return ((flags >> (bit & kFlagBitMask)) & 1u) != 0u;
}

[[nodiscard]] bool TimerExpired(Cursor& cursor) noexcept {
    const u16 prev = cursor.timer;
    cursor.timer = static_cast<u16>(prev - 1u);
    return prev == 0u;
}

void SpawnCam(Host& h, const OgreRoadChapterOps& ops, const SpawnCameraSpec& spec) noexcept {
    if (!ops.set_active_cam_slot || !ops.spawn_cam_spec) return;
    const u8 slot = h.find_free_spawned(h.user);
    ops.set_active_cam_slot(h.user, slot);
    if (slot != kSlotNone) ops.spawn_cam_spec(h.user, slot, spec);
}

void StepPlantArrivalLate(Host& h) noexcept {
    switch (h.cursor->sub_step) {
    case kSubPlantWaitXa:
        if (h.xa_idle(h.user) != 0u) {
            h.vars->bytes[0] = kVarPlantCue12;
            h.bgm_play(h.user, kBgmPlant, static_cast<i32>(kBgmCueLevel), static_cast<i32>(kBgmCueShape));
            h.cursor->sub_step = kSubPlantDone;
        }
        break;
    case kSubPlantDone:
        if (h.vars->bytes[0] == kVarPlantCue12) {
            h.set_game_flags(h.user, static_cast<u16>(h.game_flags(h.user) ^ kFlagScrollLock));
            h.set_flag(h.user, kFlagPlantDone);
            h.clear_flag(h.user, kFlagPlantClear);
            h.clear_script(h.user);
            ReturnToStart(h);
        }
        break;
    case kSubPlantTalk:
        h.set_flag(h.user, kFlagPlantTalkDone);
        h.area_change(h.user, static_cast<i32>(kAreaPlant), kPlantTalkX, kPlantTalkY, kAreaEntryLoad | kFacingLeft);
        h.cursor->sub_step = kSubPlantTalkDone;
        break;
    case kSubPlantTalkDone:
        if (h.vars->bytes[0] == kVarPlantTalkCue) {
            h.set_flag(h.user, kFlagPlantTalkDone);
            h.clear_script(h.user);
            ReturnToStart(h);
        }
        break;
    default:
        break;
    }
}

void StepPlantArrival(Host& h, const OgreRoadChapterOps& ops) noexcept {
    if (h.cursor->sub_step >= kSubPlantWaitXa) {
        StepPlantArrivalLate(h);
        return;
    }
    switch (h.cursor->sub_step) {
    case 0u:
        if (ops.area_walk_flags && (ops.area_walk_flags(h.user) & kWalkFlagsMask) != 0u) break;
        h.set_game_flags(h.user, static_cast<u16>(h.game_flags(h.user) | kFlagScrollLock));
        h.start_scroll(h.user, 1);
        h.setup_party(h.user, kPresetPlant);
        h.cursor->sub_step = 2u;
        break;
    case 2u:
        if (h.vars->bytes[0] == kVarPlantCue12) {
            h.vars->bytes[0] = 0u;
            h.vars->bytes[2] = 0u;
            h.set_flag(h.user, kFlagPlantArrived);
            h.area_change(h.user, static_cast<i32>(kAreaPlant), kPlantArrivedX, kPlantArrivedY,
                          kAreaEntryLoad | kFacingDownLeft);
            h.cursor->sub_step = kSubPlantWaitCam;
        }
        break;
    case kSubPlantWaitCam:
        if (!ops.camera_moving || ops.camera_moving(h.user) == 0u) {
            h.vars->bytes[0] = 1u;
            h.cursor->sub_step = kSubPlantXa;
        }
        break;
    case kSubPlantXa:
        if (h.vars->bytes[0] == kVarPlantCue11) {
            h.seq_fade_out(h.user, 0, 0, kSeqFadeLevel, kSeqFadeTicks);
            h.xa_start(h.user, kXaPlant, 1);
            h.cursor->sub_step = kSubPlantWaitXa;
        }
        break;
    default:
        break;
    }
}

void StepFactoryConsoles(Host& h) noexcept {
    switch (h.cursor->sub_step) {
    case kSubConsole1:
        h.setup_party(h.user, kPresetConsole1);
        h.set_flag(h.user, kFlagConsole1);
        h.area_change(h.user, static_cast<i32>(kAreaHiddenFactoryEntrance), kConsole1X, kConsole1Y,
                      kAreaEntryLoad | kFacingDown);
        h.cursor->sub_step = kSubConsole1Done;
        break;
    case kSubConsole2:
        h.setup_party(h.user, kPresetConsole2);
        h.area_change(h.user, static_cast<i32>(kAreaHiddenFactoryRooms), kConsole2X, kConsole2Y,
                      kAreaEntryLoad | kFacingRight);
        h.set_flag(h.user, kFlagConsole2);
        h.cursor->sub_step = kSubConsole2Done;
        break;
    case kSubConsole4:
        h.setup_party(h.user, kPresetConsole4);
        h.area_change(h.user, static_cast<i32>(kAreaHiddenFactoryRooms), kConsole4X, kConsole4Y,
                      kAreaEntryLoad | kFacingRight);
        h.set_flag(h.user, kFlagConsole4);
        h.cursor->sub_step = kSubConsole4Done;
        break;
    case kSubConsole6:
        h.setup_party(h.user, kPresetConsole6);
        h.area_change(h.user, static_cast<i32>(kAreaHiddenFactoryRooms), kConsole6X, kConsole6Y,
                      kAreaEntryLoad | kFacingRight);
        h.set_flag(h.user, kFlagConsole6);
        h.set_flag(h.user, kFlagConsole4Ready);
        h.cursor->sub_step = kSubConsole6Done;
        break;
    case kSubConsole1Done:
    case kSubConsole2Done:
    case kSubConsole4Done:
    case kSubConsole6Done:
        h.clear_script(h.user);
        ReturnToStart(h);
        break;
    default:
        break;
    }
}

void StepFactorySlugOutro(Host& h, const OgreRoadChapterOps& ops) noexcept {
    switch (h.cursor->sub_step) {
    case kSubSlugBattle:
        if (h.window_busy(h.user) == 0u) {
            h.battle_encounter(h.user, TileHalfCoord(kSlugEncounterHalfX), TileHalfCoord(kSlugHalfY),
                               kEncounterHugeSlug);
            h.battle_scripted(h.user, static_cast<i32>(kBattleHugeSlug));
            h.vars->bytes[0] = 2u;
            h.cursor->sub_step = kSubSlugAfter;
        }
        break;
    case kSubSlugMsg:
        if (h.vars->bytes[0] == kVarSlugAfterCue) {
            if (ops.has_party_member && ops.has_party_member(h.user, kCharGarr) != 0u) {
                h.start_message(h.user, kMsgFactorySlugGarr);
            } else if (ops.has_party_member && ops.has_party_member(h.user, kCharRei) != 0u) {
                h.start_message(h.user, kMsgFactorySlugRei);
            }
            h.cursor->sub_step = kSubSlugWaitCam;
        }
        break;
    case kSubSlugWaitCam:
        if (!ops.camera_moving || ops.camera_moving(h.user) == 0u) {
            h.setup_party(h.user, kPresetSlugDone);
            h.cursor->sub_step = kSubSlugDone;
        }
        break;
    case kSubSlugDone:
        if (h.vars->bytes[0] == 1u) {
            h.set_flag(h.user, kFlagFactoryBossDone);
            h.set_game_flags(h.user, static_cast<u16>(h.game_flags(h.user) ^ kFlagScrollLock));
            h.clear_script(h.user);
            ReturnToStart(h);
        }
        break;
    default:
        break;
    }
}

void StepFactorySlugBattle(Host& h, const OgreRoadChapterOps& ops) noexcept {
    if (h.cursor->sub_step >= kSubSlugBattle) {
        StepFactorySlugOutro(h, ops);
        return;
    }
    switch (h.cursor->sub_step) {
    case kSubSlugIntro:
        h.setup_party(h.user, 0);
        h.cursor->sub_step = kSubSlugIntroDone;
        break;
    case kSubSlugIntroDone:
        if (h.vars->bytes[0] == 1u) {
            h.set_flag(h.user, kFlagFactorySlugIntro);
            FinishScriptAndReset(h, false);
        }
        break;
    case kSubSlugPower:
        h.play_se(h.user, AreaSe(kSeSlugPower));
        if (ops.set_area_scene_mode) ops.set_area_scene_mode(h.user, kSceneModeSlug);
        h.setup_party(h.user, 2);
        h.cursor->sub_step = kSubSlugPowerDone;
        break;
    case kSubSlugPowerDone:
        if (h.vars->bytes[0] == 1u) {
            h.clear_script(h.user);
            ReturnToStart(h);
        }
        break;
    case kSubSlugWarp:
        h.area_change(h.user, static_cast<i32>(kAreaHiddenFactoryHugeSlug), TileHalfCoord(kSlugWarpHalfX),
                      TileHalfCoord(kSlugHalfY), kAreaEntryLoad | kFacingRight);
        h.cursor->sub_step = kSubSlugSetup;
        break;
    case kSubSlugSetup:
        h.set_game_flags(h.user, static_cast<u16>(h.game_flags(h.user) | kFlagScrollLock));
        h.set_ui_mode(h.user, kUiFadeIn);
        h.set_area_draw_flags(h.user, kAreaDrawAll);
        h.play_se(h.user, AreaSe(kSeSlugSetup));
        if (ops.set_area_scene_mode) ops.set_area_scene_mode(h.user, kSceneModeSlug);
        h.cursor->sub_step = kSubSlugBattle;
        break;
    default:
        break;
    }
}

void StepAngelTowerLate(Host& h, const OgreRoadChapterOps& ops) noexcept {
    switch (h.cursor->sub_step) {
    case kSubTowerCam2:
        if (h.vars->bytes[0] == kVarTowerCue28) {
            SpawnCam(h, ops, {0, 0, kTowerCam2Z, kTowerCam2Layer});
            h.cursor->sub_step = kSubTowerWait;
        }
        break;
    case kSubTowerWait:
        if (h.vars->bytes[0] == kVarTowerCue29) {
            h.cursor->timer = kTowerTimer120;
            h.cursor->sub_step = kSubTowerCam3;
        }
        break;
    case kSubTowerCam3:
        if (TimerExpired(*h.cursor)) {
            SpawnCam(h, ops, {0, 0, kAngle45, kTowerCam3Layer});
            h.cursor->sub_step = kSubTowerFinish;
        }
        break;
    case kSubTowerFinish: {
        const u8 slot = ops.active_cam_slot ? ops.active_cam_slot(h.user) : kSlotNone;
        const u8 flags = (ops.spawned_flags && slot != kSlotNone) ? ops.spawned_flags(h.user, slot) : 0u;
        if ((flags & kActorInUse) == 0u) {
            SpawnCam(h, ops, {kTowerCam4X, 0, 0, kTowerCam3Layer});
            h.clear_script(h.user);
            ReturnToStart(h);
        }
        break;
    }
    default:
        break;
    }
}

void StepAngelTower(Host& h, const OgreRoadChapterOps& ops) noexcept {
    if (h.cursor->sub_step >= kSubTowerCam2) {
        StepAngelTowerLate(h, ops);
        return;
    }
    switch (h.cursor->sub_step) {
    case 0u:
        h.setup_party(h.user, 2);
        h.vars->bytes[0] = kVarTowerInit;
        h.cursor->sub_step = 1u;
        break;
    case 1u:
        if (h.vars->bytes[0] == kVarTowerCue25) {
            SpawnCam(h, ops, {kTowerCam1X, 0, kTowerCam1Z, kTowerCam1Layer});
            h.cursor->sub_step = 2u;
        }
        break;
    case 2u:
        if (h.vars->bytes[0] == kVarTowerCue26) {
            if (ops.spawn_typed_actor) {
                const u8 slot = h.find_free_spawned(h.user);
                if (slot != kSlotNone) ops.spawn_typed_actor(h.user, slot, kActorTower);
            }
            h.cursor->timer = kTowerTimer95;
            h.cursor->sub_step = kSubTowerDelay;
        }
        break;
    case kSubTowerDelay:
        if (TimerExpired(*h.cursor)) {
            h.cursor->sub_step = kSubTowerCam2;
            h.vars->bytes[0] = static_cast<u8>(h.vars->bytes[0] + 1u);
        }
        break;
    default:
        break;
    }
}

void StepWyndiaEscapeLate(Host& h, const OgreRoadChapterOps& ops) noexcept {
    switch (h.cursor->sub_step) {
    case kSubWyndiaTeleporter:
        if (ops.set_scenario2_flag) ops.set_scenario2_flag(h.user, kFlagScenario2Basement);
        h.set_flag(h.user, kFlagCastleBasementOpen);
        h.area_change(h.user, static_cast<i32>(kAreaWyndiaBasementTeleporter), TileCoord(kTeleporterTileX),
                      TileHalfCoord(kTeleporterHalfY), kAreaEntryLoad | kFacingDown);
        h.cursor->sub_step = kSubWyndiaDurandal;
        break;
    case kSubWyndiaDurandal:
        if (ops.set_event_flag) ops.set_event_flag(h.user, kEventDurandal);
        h.set_flag(h.user, kFlagDurandalDone);
        h.area_change(h.user, static_cast<i32>(kAreaDurandal), TileCoord(kDurandalTileX), TileCoord(kDurandalTileY),
                      kAreaEntryLoad | kFacingDown);
        h.cursor->sub_step = kSubWyndiaWorld;
        break;
    case kSubWyndiaWorld:
        h.set_flag(h.user, kFlagWyndiaWorldA);
        h.set_flag(h.user, kFlagWyndiaWorldB);
        if (ops.set_event_flag) ops.set_event_flag(h.user, kEventWyndiaWorld);
        h.area_change(h.user, static_cast<i32>(kAreaWyndiaWorldMap), TileCoord(kWyndiaMapTileX),
                      TileCoord(kWyndiaMapTileY), kFacingDownRight);
        FinishScriptAndReset(h, false);
        break;
    default:
        break;
    }
}

void StepWyndiaEscape(Host& h, const OgreRoadChapterOps& ops) noexcept {
    if (h.cursor->sub_step >= kSubWyndiaTeleporter) {
        StepWyndiaEscapeLate(h, ops);
        return;
    }
    switch (h.cursor->sub_step) {
    case 0u:
        h.setup_party(h.user, 1);
        h.set_flag(h.user, kFlagWyndiaEscapeDone);
        h.area_change(h.user, static_cast<i32>(kAreaWyndiaLower), TileCoord(kWyndiaLowerTileX),
                      TileCoord(kWyndiaLowerTileY), kAreaEntryLoad | kFacingDown);
        h.cursor->sub_step = kSubWyndiaLowerDone;
        break;
    case kSubWyndiaLowerDone:
        if (h.vars->bytes[0] == kVarWyndiaCue19) {
            h.scenario_dispatch(h.user, kScenarioWyndiaLower);
            h.set_flag(h.user, kFlagWyndiaLowerDone);
            h.clear_script(h.user);
            ReturnToStart(h);
        }
        break;
    case kSubWyndiaCastlePrompt:
        if (h.game_request(h.user) != kRequestMessage) {
            if (ops.clear_scenario2_flag) ops.clear_scenario2_flag(h.user, kFlagScenario2Basement);
            h.vars->bytes[0] = 1u;
            h.setup_party(h.user, 2);
            h.cursor->sub_step = kSubWyndiaCastleWarp;
        }
        break;
    case kSubWyndiaCastleWarp:
        if (h.vars->bytes[0] == kVarWyndiaCue4) {
            h.vars->bytes[0] = 0u;
            h.area_change(h.user, static_cast<i32>(kAreaWyndiaCastle), TileCoord(kWyndiaCastleTileX),
                          TileCoord(kWyndiaCastleTileY), kWyndiaCastleEntry);
            h.cursor->sub_step = kSubWyndiaCastleDone;
        }
        break;
    case kSubWyndiaCastleDone:
        if (h.vars->bytes[0] == kVarWyndiaCue0F) {
            h.set_flag(h.user, kFlagWyndiaCastleDone);
            h.clear_script(h.user);
            ReturnToStart(h);
        }
        break;
    default:
        break;
    }
}

void StepSimpleClear(Host& h, u32 flag_bit, bool set_flag) noexcept {
    if (set_flag) h.set_flag(h.user, flag_bit);
    h.clear_script(h.user);
    ReturnToStart(h);
}

[[nodiscard]] FactoryPuzzleAction EvalConsoleSub(u64 flags, u32 req1, u32 req2, u32 done_flag, u8 open_sub) noexcept {
    if (!HasFlag(flags, req1)) return {true, OgreRoadChapterStep::FactoryConsoles, kConsoleSubWarn1};
    if (!HasFlag(flags, req2)) return {true, OgreRoadChapterStep::FactoryConsoles, kConsoleSubWarn2};
    return {true, OgreRoadChapterStep::FactoryConsoles, HasFlag(flags, done_flag) ? kConsoleSubDone : open_sub};
}

} // namespace

FactoryPuzzleAction EvaluateFactoryConsole(u8 lead_char_id, u8 console_index, u64 flags) noexcept {
    if (lead_char_id != kCharMomo) return {true, OgreRoadChapterStep::FactoryConsoles, 0u};
    if (console_index == 0u) {
        return {true, OgreRoadChapterStep::FactoryConsoles,
                HasFlag(flags, kFlagConsole1) ? kConsoleSubDone : kSubConsole1};
    }
    if (console_index == 1u) return EvalConsoleSub(flags, kFlagConsole1, kFlagConsole3, kFlagConsole2, kSubConsole2);
    if (console_index == 2u) return EvalConsoleSub(flags, kFlagConsole3, kFlagConsole5, kFlagConsole4, kSubConsole4);
    if (console_index != kConsoleIndexMax) return {};
    if (!HasFlag(flags, kFlagConsole5)) return {true, OgreRoadChapterStep::FactoryConsoles, kConsoleSubWarn1};
    if (!HasFlag(flags, kFlagFactorySlugIntro)) return {true, OgreRoadChapterStep::FactoryConsoles, kConsoleSubWarn2};
    if (!HasFlag(flags, kFlagConsole4Ready)) {
        return {true, OgreRoadChapterStep::FactoryConsoles, kSubConsole6, false, 0u, 0u, false, false, true};
    }
    return {true, OgreRoadChapterStep::FactoryConsoles,
            HasFlag(flags, kFlagConsole6) ? kConsoleSubDone : kConsoleSubReady};
}

FactoryPuzzleAction EvaluateFactoryDoor(u8 lead_char_id, bool upper_door, u64 flags) noexcept {
    if (lead_char_id != kCharMomo) return {true, OgreRoadChapterStep::FactoryConsoles, 0u};
    const u32 req1 = upper_door ? kFlagConsole1 : kFlagConsole2;
    const u32 req2 = upper_door ? kFlagConsole3 : kFlagConsole5;
    const u32 req3 = upper_door ? kFlagConsole2 : kFlagConsole4;
    if (!HasFlag(flags, req1)) return {true, OgreRoadChapterStep::FactoryConsoles, kConsoleSubWarn1};
    if (!HasFlag(flags, req2)) return {true, OgreRoadChapterStep::FactoryConsoles, kConsoleSubWarn2};
    if (!HasFlag(flags, req3)) return {true, OgreRoadChapterStep::FactoryConsoles, kConsoleSubLocked};
    return {true, OgreRoadChapterStep::Idle, 0u, false, 0u, upper_door ? kDoorModeUpper : kDoorModeLower, true, false,
            false};
}

FactoryPuzzleAction ToggleFactoryPowerSwitch(u64& flags) noexcept {
    if (!HasFlag(flags, kFlagPowerSwitch)) {
        flags |= (1ULL << kFlagPowerSwitch);
        return {true, OgreRoadChapterStep::Idle, 0u, true, kFlagPowerSwitch, 0u, false, true, false};
    }
    return {true, OgreRoadChapterStep::FactorySlug, kConsoleSubLocked};
}

FactoryPuzzleAction ReadFactoryTerminal(u8 terminal_index, u64& flags) noexcept {
    if (terminal_index >= kTerminalCount) return {};
    if (!HasFlag(flags, kFlagPowerSwitch)) return {true, OgreRoadChapterStep::FactorySlug, kConsoleSubDone};
    const u32 flag_bit = kFlagTerm1 + static_cast<u32>(terminal_index);
    flags |= (1ULL << flag_bit);
    return {true, OgreRoadChapterStep::FactorySlug, terminal_index, true, flag_bit};
}

FactoryPuzzleAction CheckFactoryExit(u64 flags) noexcept {
    if (!HasFlag(flags, kFlagFactoryExitDone)) return {true, OgreRoadChapterStep::FactoryBoss, kSubSlugPower};
    return {};
}

FactoryPuzzleAction CheckReiLock(u8 lead_char_id, u64 flags) noexcept {
    if (HasFlag(flags, kFlagReiLockDone)) return {};
    if (lead_char_id != kCharRei) return {true, OgreRoadChapterStep::WyndiaEscape, kReiLockNoReiSub};
    return {true, OgreRoadChapterStep::WyndiaEscape, kReiLockSub, false, 0u, 0u, false, false, true};
}

void StepWeretigerAmbush(Host& host, const ogre_road::OgreOps& ops) noexcept {
    ogre_road::StepOgreRoad(host, ops);
}

void StepOgreRoadChapter(Host& host, const OgreRoadChapterOps& ops) noexcept {
    const auto step = static_cast<OgreRoadChapterStep>(host.cursor->step);
    if (step == OgreRoadChapterStep::EygnockRoad || step == OgreRoadChapterStep::YggdrasilMeet ||
        step == OgreRoadChapterStep::PlantSwitches || step == OgreRoadChapterStep::PlantTalk ||
        step == OgreRoadChapterStep::CastleTalk || step == OgreRoadChapterStep::RhapalaGate) {
        StepSimpleClear(host, 0u, false);
        return;
    }
    switch (step) {
    case OgreRoadChapterStep::PlantArrival:
        StepPlantArrival(host, ops);
        break;
    case OgreRoadChapterStep::FactoryConsoles:
        StepFactoryConsoles(host);
        break;
    case OgreRoadChapterStep::FactoryRooms:
        StepSimpleClear(host, kFlagFactoryRoomsDone, true);
        break;
    case OgreRoadChapterStep::FactorySlug:
        StepFactorySlugBattle(host, ops);
        break;
    case OgreRoadChapterStep::FactoryBoss:
        momo_tower::StepFactoryBoss(host, ops.factory);
        break;
    case OgreRoadChapterStep::AngelTower:
        StepAngelTower(host, ops);
        break;
    case OgreRoadChapterStep::PlantCamp:
        momo_tower::StepPlantCamp(host);
        break;
    case OgreRoadChapterStep::WyndiaEscape:
        StepWyndiaEscape(host, ops);
        break;
    default:
        break;
    }
}

} // namespace bof3::story::early_adult
