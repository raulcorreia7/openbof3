#include "scena08_adult_mine.hpp"

#include <array>

namespace bof3::story::early_adult {
namespace {

using namespace domain::scenario;

constexpr usize kVarSlot3 = 3u;
constexpr u32 kFlagBitMask = 63u;
constexpr i32 kBgmAwakening = 0x2B;
constexpr i32 kBgmAwakeningShape = 0x40;
constexpr i32 kBgmMikbaFadeTicks = 0x20;
constexpr u16 kWaitTicks60 = 60u;
constexpr u16 kWaitTicks64 = 64u;
constexpr u16 kWaitTicks30 = 30u;
constexpr u16 kWaitTicks16 = 16u;
constexpr u16 kWaitTicks12 = 12u;
constexpr u16 kWaitTicks120 = 120u;
constexpr u32 kSeAwakeningCue = 4u;

constexpr u8 kSubAwakeningSpawn = 4u;
constexpr u8 kSubAwakeningFadeOut = 5u;
constexpr u8 kSubAwakeningStop = 6u;
constexpr u8 kSubAwakeningWarp = 7u;
constexpr u8 kSubAwakeningWaitWin = 8u;
constexpr u8 kSubAwakeningFadeIn = 9u;
constexpr u8 kSubAwakeningCue17 = 10u;
constexpr u8 kSubAwakeningFinalWarp = 11u;
constexpr u8 kSubAwakeningDone = 12u;
constexpr u8 kSubWagesWarn = 5u;
constexpr u8 kSubWagesWarnWait = 6u;
constexpr u8 kSubWagesPay = 10u;
constexpr u8 kSubDepartWaitArea = 100u;
constexpr u8 kSubDepartCamp2 = 3u;
constexpr u8 kSubDepartFinish = 4u;
constexpr u8 kSubHouseTimer = 10u;
constexpr u8 kSubHouseStep1 = 11u;
constexpr u8 kSubHouseStep2 = 12u;
constexpr u8 kSubHouseStep3 = 13u;
constexpr u8 kSubHouseExit = 20u;
constexpr u8 kSubManorFinish = 5u;
constexpr u8 kSubSynCam1 = 10u;
constexpr u8 kSubSynCam2 = 11u;
constexpr u8 kSubSynWait = 12u;
constexpr u8 kSubMikbaSpawnWait = 100u;
constexpr u8 kSubMikbaScene = 3u;
constexpr u8 kSubMikbaSpawn2 = 4u;
constexpr u8 kSubMikbaDelay2 = 5u;
constexpr u8 kSubMikbaMsg = 6u;
constexpr u8 kSubMikbaReunion = 7u;
constexpr u8 kSubMikbaFormation = 8u;
constexpr u8 kSubMikbaBattle = 9u;
constexpr u8 kSubMikbaScripted = 10u;
constexpr u8 kSubMikbaPostBattle = 11u;
constexpr u8 kSubMikbaOutroStart = 12u;
constexpr u8 kSubMikbaOutroFade = 13u;
constexpr u8 kSubMikbaOutroWarp = 14u;
constexpr u8 kSubMikbaOutroDone = 15u;

constexpr u8 kVarAwakeningCue4 = 4u;
constexpr u8 kVarAwakeningCue10 = 0x10u;
constexpr u8 kVarAwakeningCue16 = 0x16u;
constexpr u8 kVarAwakeningCue17 = 0x17u;
constexpr u8 kVarAwakeningCue1D = 0x1Du;
constexpr u8 kVarEnterMineCue = 0x12u;
constexpr u8 kVarWagesInit = 0x0Au;
constexpr u8 kVarDepartCue6 = 6u;
constexpr u8 kVarDepartCue8 = 8u;
constexpr u8 kVarSynCue6 = 6u;
constexpr u8 kVarMikbaCue3 = 3u;
constexpr u8 kVarMikbaCue8 = 8u;
constexpr u8 kVarMikbaCue17 = 0x17u;
constexpr u8 kVarMikbaCue1A = 0x1Au;
constexpr u8 kVarMikbaCue1E = 0x1Eu;

constexpr u8 kActorAwakening = 0x52u;
constexpr u8 kActorDepart = 0x57u;
constexpr u8 kActorMikbaA = 0x5Fu;
constexpr u8 kActorMikbaAMode = 8u;
constexpr u8 kActorMikbaB = 0x60u;
constexpr u16 kGameFlagAwakening = 0x20u;
constexpr u8 kRequestReiReunion = 6u;
constexpr i32 kPresetManorVisit = 5;
constexpr i32 kPresetMikbaScene = 5;
constexpr i32 kScenarioMikbaScene = 5;
constexpr i32 kScenarioMikbaOutro = 6;
constexpr i32 kPresetMikbaOutro = 3;
constexpr i32 kEncounterMikba = 0x22;

constexpr i32 kDaunaGarrTileX = 100;
constexpr i32 kDaunaGarrTileY = 20;
constexpr i32 kDaunaGarrIntroX = 101;
constexpr i32 kDaunaGarrIntroY = 8;
constexpr i32 kDaunaGarrMidY = 18;
constexpr i32 kWagesExitTileX = 44;
constexpr i32 kWagesExitHalfY = 29;
constexpr i32 kDepartWorkerX = 78;
constexpr i32 kDepartWorkerY = 52;
constexpr i32 kDepartCamp1HalfX = 61;
constexpr i32 kDepartCamp1HalfY = 13;
constexpr i32 kDepartCamp2HalfX = 19;
constexpr i32 kDepartCamp2TileY = 24;
constexpr i32 kDepartMapX = 27;
constexpr i32 kDepartMapY = 33;
constexpr i32 kMcNeilRestTileX = 92;
constexpr i32 kMcNeilRestHalfY = 147;
constexpr i32 kHouseBalioCoordX = 0x138000;
constexpr i32 kHouseBalioCoordY = 0x238000;
constexpr i32 kFarmTileX = 25;
constexpr i32 kFarmTileY = 16;
constexpr i32 kManorAreaHalfX = 51;
constexpr i32 kManorAreaTileY = 81;
constexpr i32 kSynCam1AngleX = -748;
constexpr i32 kSynCam1AngleZ = 182;
constexpr i32 kSynCam2AngleX = -682;
constexpr u8 kSynCamLayer = 0x20u;
constexpr i32 kMikbaTileX = 21;
constexpr i32 kMikbaTileY = 25;
constexpr i32 kMikbaOutTileX = 17;
constexpr i32 kMikbaOutTileY = 23;

constexpr i32 kWagesStepTileX = 51;
constexpr i32 kWagesStepTileY0 = 39;
constexpr i32 kWagesStepTileY1 = 40;
constexpr i32 kLevettStepTileX = 56;
constexpr i32 kLevettStepMinY = 46;
constexpr i32 kLevettStepMaxY = 50;
constexpr i32 kHouseTriggerX = 0x2F;
constexpr i32 kHouseTriggerMaxY = 0x1F;
constexpr i32 kHouseExitX = 7;
constexpr i32 kHouseExitY = 0x13;
constexpr u32 kSeHouseExit = 4u;

constexpr i32 kBoxWagesX0 = 0x1C;
constexpr i32 kBoxWagesX1 = 0x1E;
constexpr i32 kBoxWagesY0 = 0x2B;
constexpr i32 kBoxWagesY1 = 0x2D;
constexpr i32 kBoxManorX0 = 0x1C;
constexpr i32 kBoxManorX1 = 0x1E;
constexpr i32 kBoxManorY0 = -1000;
constexpr i32 kBoxManorY1 = 4;
constexpr i32 kBoxOgreX0 = 0x45;
constexpr i32 kBoxOgreX1 = 0x48;
constexpr i32 kBoxOgreY0 = 0x37;
constexpr i32 kBoxOgreY1 = 0x3A;
constexpr i32 kBoxMikbaX0 = 0x20;
constexpr i32 kBoxMikbaX1 = 0x26;
constexpr i32 kBoxMikbaY0 = 0x0F;
constexpr i32 kBoxMikbaY1 = 10000;

[[nodiscard]] bool HasFlag(u64 flags, u32 bit) noexcept {
    return ((flags >> (bit & kFlagBitMask)) & 1u) != 0u;
}

[[nodiscard]] bool TimerExpired(Cursor& cursor) noexcept {
    const u16 prev = cursor.timer;
    cursor.timer = static_cast<u16>(prev - 1u);
    return prev == 0u;
}

void SpawnActorIfFree(Host& h, const AdultMineOps& ops, u8 actor_type, u8 mode) noexcept {
    if (!ops.spawn_typed_actor) return;
    const u8 slot = h.find_free_spawned(h.user);
    if (slot != kSlotNone) ops.spawn_typed_actor(h.user, slot, actor_type, mode);
}

void SpawnCamIfFree(Host& h, const AdultMineOps& ops, const SpawnCameraSpec& spec) noexcept {
    if (!ops.set_active_cam_slot || !ops.spawn_cam_spec) return;
    const u8 slot = h.find_free_spawned(h.user);
    ops.set_active_cam_slot(h.user, slot);
    if (slot != kSlotNone) ops.spawn_cam_spec(h.user, slot, spec);
}

void StepAwakeningEarly(Host& h, const AdultMineOps& ops) noexcept {
    switch (h.cursor->sub_step) {
    case 0u:
        if (h.cursor->timer > 0u) --h.cursor->timer;
        if (h.cursor->timer != 0u) break;
        h.bgm_play(h.user, kBgmAwakening, static_cast<i32>(kBgmCueLevel), kBgmAwakeningShape);
        h.cursor->timer = kWaitTicks60;
        h.cursor->sub_step = 1u;
        [[fallthrough]];
    case 1u:
        if (h.cursor->timer > 0u) --h.cursor->timer;
        if (h.cursor->timer != 0u) break;
        h.cursor->timer = 0u;
        h.cursor->sub_step = 2u;
        h.set_area_draw_flags(h.user, kAreaDrawAll);
        h.vars->bytes[0] = 1u;
        break;
    case 2u:
        if (h.vars->bytes[0] == kVarAwakeningCue4) {
            SpawnActorIfFree(h, ops, kActorAwakening, 0u);
            h.cursor->sub_step = kSubAwakeningSpawn;
        }
        break;
    case kSubAwakeningSpawn:
        if (h.vars->bytes[0] == kVarAwakeningCue10) {
            h.set_ui_mode(h.user, kUiSlowFadeOut);
            h.cursor->sub_step = kSubAwakeningFadeOut;
        }
        break;
    case kSubAwakeningFadeOut:
        if (h.window_busy(h.user) == 0u) {
            h.set_area_draw_flags(h.user, 0u);
            h.cursor->timer = kWaitTicks64;
            h.bgm_fade_out(h.user, h.bgm_id(h.user), static_cast<i32>(kBgmCueLevel), kBgmAwakeningShape);
            h.cursor->sub_step = kSubAwakeningStop;
        }
        break;
    default:
        break;
    }
}

void StepAwakeningLateFinish(Host& h) noexcept {
    switch (h.cursor->sub_step) {
    case kSubAwakeningFadeIn:
        if (h.cursor->timer > 0u) --h.cursor->timer;
        if (h.cursor->timer != 0u) break;
        h.play_se(h.user, AreaSe(kSeAwakeningCue));
        h.set_area_draw_flags(h.user, kAreaDrawAll);
        h.set_ui_mode(h.user, kUiFadeIn);
        h.cursor->sub_step = kSubAwakeningCue17;
        break;
    case kSubAwakeningCue17:
        if (h.window_busy(h.user) == 0u) {
            h.vars->bytes[0] = kVarAwakeningCue17;
            h.cursor->sub_step = kSubAwakeningFinalWarp;
        }
        break;
    case kSubAwakeningFinalWarp:
        if (h.vars->bytes[0] == kVarAwakeningCue1D) {
            h.area_change(h.user, static_cast<i32>(kAreaDaunaMineGarr), TileCoord(kDaunaGarrTileX),
                          TileCoord(kDaunaGarrTileY), kFacingDown);
            h.set_flag(h.user, kFlagAwakeningDone);
            h.cursor->sub_step = kSubAwakeningDone;
            h.set_game_flags(h.user, static_cast<u16>(h.game_flags(h.user) | kGameFlagAwakening));
        }
        break;
    case kSubAwakeningDone:
        if (h.window_busy(h.user) == 0u) {
            h.vars->bytes[0] = 0u;
            h.clear_script(h.user);
            ReturnToStart(h);
        }
        break;
    default:
        break;
    }
}

void StepAwakeningLate(Host& h, const AdultMineOps& ops) noexcept {
    if (h.cursor->sub_step >= kSubAwakeningFadeIn) {
        StepAwakeningLateFinish(h);
        return;
    }
    switch (h.cursor->sub_step) {
    case kSubAwakeningStop:
        if (h.cursor->timer > 0u) --h.cursor->timer;
        if (h.cursor->timer != 0u) break;
        h.seq_stop(h.user, 0, 0);
        if (ops.promote_adult_party) ops.promote_adult_party(h.user);
        h.run_scenario(h.user, 0);
        h.area_change(h.user, static_cast<i32>(kAreaDaunaMineGarr), TileCoord(kDaunaGarrIntroX),
                      TileCoord(kDaunaGarrIntroY), kFacingUp);
        h.set_prev_selection(h.user, kSlotNone);
        h.cursor->sub_step = kSubAwakeningWarp;
        break;
    case kSubAwakeningWarp:
        if (h.vars->bytes[0] == kVarAwakeningCue16) {
            h.area_change(h.user, static_cast<i32>(kAreaDaunaMineGarr), TileCoord(kDaunaGarrTileX),
                          TileCoord(kDaunaGarrMidY), kFacingUp);
            h.set_prev_selection(h.user, kSlotNone);
            h.set_flag(h.user, kFlagAwakeningCut);
            h.cursor->sub_step = kSubAwakeningWaitWin;
        }
        break;
    case kSubAwakeningWaitWin:
        if (h.window_busy(h.user) == 0u) {
            h.cursor->timer = kWaitTicks30;
            h.cursor->sub_step = kSubAwakeningFadeIn;
        }
        break;
    default:
        break;
    }
}

void StepEnterMine(Host& h, const AdultMineOps& ops) noexcept {
    switch (h.cursor->sub_step) {
    case 0u:
        h.cursor->sub_step = 1u;
        break;
    case 1u:
        if (h.vars->bytes[kVarSlot3] == kVarEnterMineCue) {
            h.cursor->timer = kWaitTicks16;
            h.cursor->sub_step = 2u;
        }
        break;
    case 2u:
        if (TimerExpired(*h.cursor)) {
            h.set_flag(h.user, kFlagMineEntry);
            if (ops.set_mine_entry_event) ops.set_mine_entry_event(h.user);
            ReturnToStart(h);
        }
        break;
    default:
        break;
    }
}

void StepMineWages(Host& h, const AdultMineOps& ops) noexcept {
    switch (h.cursor->sub_step) {
    case 0u:
        h.vars->bytes[0] = kVarWagesInit;
        h.setup_party(h.user, 1);
        h.cursor->sub_step = 1u;
        break;
    case 1u:
        if (h.vars->bytes[0] == 0u) {
            h.clear_script(h.user);
            h.set_flag(h.user, kFlagMineWagesStarted);
            h.cursor->sub_step = 2u;
        }
        break;
    case 2u:
        if (ops.party_member_offscreen && ops.party_member_offscreen(h.user, h.vars->bytes[kVarSlot3]) != 0u) {
            h.setup_party(h.user, 2);
            ReturnToStart(h);
        }
        break;
    case kSubWagesWarn:
        WaitMessage(h, kMsgMineWagesWait, kSubWagesWarnWait);
        break;
    case kSubWagesWarnWait:
        if (h.game_request(h.user) != kRequestMessage) {
            h.clear_script(h.user);
            ReturnToStart(h);
        }
        break;
    case kSubWagesPay:
        if (h.vars->bytes[0] == kVarWagesInit) {
            h.vars->bytes[0] = 0u;
            h.set_flag(h.user, kFlagMineWagesPaid);
            if (ops.grant_zenny) ops.grant_zenny(h.user, kMineWagesZenny);
            ReturnToStart(h);
            h.clear_script(h.user);
            h.area_change(h.user, static_cast<i32>(kAreaDaunaMineAdult), TileCoord(kWagesExitTileX),
                          TileHalfCoord(kWagesExitHalfY), kFacingRight);
            h.set_game_flags(h.user, static_cast<u16>(h.game_flags(h.user) & static_cast<u16>(~kFlagScrollLock)));
        }
        break;
    default:
        break;
    }
}

void StepMineDeparture(Host& h, const AdultMineOps& ops) noexcept {
    switch (h.cursor->sub_step) {
    case 0u:
        h.area_change(h.user, static_cast<i32>(kAreaDaunaMineWorker), TileCoord(kDepartWorkerX),
                      TileCoord(kDepartWorkerY), kAreaEntryLoad | kFacingDown);
        h.set_prev_selection(h.user, kSlotNone);
        h.cursor->sub_step = kSubDepartWaitArea;
        break;
    case kSubDepartWaitArea:
        if (ops.area_id && ops.area_id(h.user) == kAreaDaunaMineWorker) {
            SpawnActorIfFree(h, ops, kActorDepart, 0u);
            h.cursor->sub_step = 1u;
        }
        break;
    case 1u:
        if (h.vars->bytes[0] == 1u) {
            h.area_change(h.user, static_cast<i32>(kAreaCampBeforeAngelTower), TileHalfCoord(kDepartCamp1HalfX),
                          TileHalfCoord(kDepartCamp1HalfY), kAreaEntryLoad | kFacingRight);
            h.set_request_type(h.user, kSlotNone);
            h.set_prev_selection(h.user, kSlotNone);
            h.cursor->sub_step = 2u;
        }
        [[fallthrough]];
    case 2u:
        if (h.vars->bytes[0] == 2u) {
            h.area_change(h.user, static_cast<i32>(kAreaCampBeforeAngelTower), TileHalfCoord(kDepartCamp2HalfX),
                          TileCoord(kDepartCamp2TileY), kAreaEntryLoad | kFacingDownRight);
            h.cursor->sub_step = kSubDepartCamp2;
        }
        break;
    case kSubDepartCamp2:
        if (h.vars->bytes[0] == kVarDepartCue6) {
            if (ops.set_area_scene_mode) ops.set_area_scene_mode(h.user, 1u);
            h.cursor->sub_step = kSubDepartFinish;
        }
        break;
    case kSubDepartFinish:
        if (h.vars->bytes[0] == kVarDepartCue8) {
            h.rebuild_party(h.user);
            h.set_flag(h.user, kFlagMineDeparted);
            h.area_change(h.user, static_cast<i32>(kAreaDaunaWorldMap), TileCoord(kDepartMapX), TileCoord(kDepartMapY),
                          kFacingRight);
            h.set_game_flags(h.user, static_cast<u16>(h.game_flags(h.user) & static_cast<u16>(~kFlagScrollLock)));
            FinishScriptAndReset(h, true);
        }
        break;
    default:
        break;
    }
}

void StepMcNeilRest(Host& h) noexcept {
    switch (h.cursor->sub_step) {
    case 0u:
        if (TimerExpired(*h.cursor)) {
            h.setup_party(h.user, 0);
            h.cursor->sub_step = 1u;
        }
        break;
    case 1u:
        if (h.vars->bytes[0] == 1u) {
            h.set_flag(h.user, kFlagMcNeilRestStarted);
            h.area_change(h.user, static_cast<i32>(kAreaMcneil), TileCoord(kMcNeilRestTileX),
                          TileHalfCoord(kMcNeilRestHalfY), kAreaEntryLoad | kFacingDown);
            h.cursor->sub_step = 2u;
        }
        break;
    case 2u:
        if (h.vars->bytes[0] == 2u) {
            h.set_flag(h.user, kFlagMcNeilRestDone);
            FinishScriptAndReset(h, false);
        }
        break;
    default:
        break;
    }
}

void StepHouseMemory(Host& h, const AdultMineOps& ops) noexcept {
    switch (h.cursor->sub_step) {
    case 0u:
        h.area_change(h.user, static_cast<i32>(kAreaCedarWoodsHouseBalioSunder), kHouseBalioCoordX, kHouseBalioCoordY,
                      kAreaEntryLoad | kFacingUp);
        h.cursor->sub_step = 1u;
        break;
    case 1u:
        if (h.vars->bytes[0] == 1u) {
            const i32 sx = ops.saved_pos_x ? ops.saved_pos_x(h.user) : 0;
            const i32 sy = ops.saved_pos_y ? ops.saved_pos_y(h.user) : 0;
            h.set_flag(h.user, kFlagHouseMemoryCut);
            h.area_change(h.user, static_cast<i32>(kAreaCedarWoodsHouseAfter), sx, sy, kAreaEntryLoad | kFacingDown);
            h.cursor->sub_step = 2u;
        }
        break;
    case kSubHouseTimer:
        if (TimerExpired(*h.cursor)) {
            h.setup_party(h.user, 0);
            h.cursor->sub_step = kSubHouseStep1;
        }
        break;
    case kSubHouseStep1:
        if (h.vars->bytes[0] == 1u) {
            h.setup_party(h.user, 1);
            h.cursor->sub_step = kSubHouseStep2;
        }
        break;
    case kSubHouseStep2:
        if (h.vars->bytes[0] == 2u) {
            h.set_flag(h.user, kFlagHouseMemoryDone);
            h.cursor->sub_step = kSubHouseStep3;
        }
        break;
    case kSubHouseExit:
        h.setup_party(h.user, 2);
        h.set_flag(h.user, kFlagHouseExitDone);
        FinishScriptAndReset(h, false);
        break;
    default:
        break;
    }
}

void StepManorVisit(Host& h) noexcept {
    switch (h.cursor->sub_step) {
    case 0u:
        h.area_change(h.user, static_cast<i32>(kAreaFarm), TileCoord(kFarmTileX), TileCoord(kFarmTileY),
                      kAreaEntryLoad | kFacingDown);
        h.set_flag(h.user, kFlagManorVisitStarted);
        h.cursor->sub_step = 1u;
        break;
    case 1u:
        if (h.vars->bytes[0] == 1u) {
            h.setup_party(h.user, kPresetManorVisit);
            h.cursor->sub_step = 2u;
        }
        break;
    case kSubManorFinish:
        if (h.vars->bytes[0] == 2u) {
            h.set_flag(h.user, kFlagManorVisitDone);
            h.area_change(h.user, static_cast<i32>(kAreaMcneilManorArea), TileHalfCoord(kManorAreaHalfX),
                          TileCoord(kManorAreaTileY), kFacingUp);
            FinishScriptAndReset(h, false);
        }
        break;
    default:
        break;
    }
}

void StepSynCity(Host& h, const AdultMineOps& ops) noexcept {
    switch (h.cursor->sub_step) {
    case 0u:
        h.clear_script(h.user);
        h.setup_party(h.user, 1);
        ReturnToStart(h);
        break;
    case kSubSynCam1:
        SpawnCamIfFree(h, ops, {kSynCam1AngleX, 0, kSynCam1AngleZ, kSynCamLayer});
        h.cursor->sub_step = kSubSynCam2;
        break;
    case kSubSynCam2:
        if (h.vars->bytes[0] == kVarSynCue6) {
            SpawnCamIfFree(h, ops, {kSynCam2AngleX, 0, kAngle45, kSynCamLayer});
            h.cursor->sub_step = kSubSynWait;
        }
        break;
    case kSubSynWait: {
        const u8 slot = ops.active_cam_slot ? ops.active_cam_slot(h.user) : kSlotNone;
        const u8 flags = (ops.spawned_flags && slot != kSlotNone) ? ops.spawned_flags(h.user, slot) : 0u;
        if ((flags & kActorInUse) == 0u) {
            h.clear_script(h.user);
            h.set_flag(h.user, kFlagSynCityDone);
            ReturnToStart(h);
        }
        break;
    }
    default:
        break;
    }
}

void StepMikbaEarly(Host& h, const AdultMineOps& ops) noexcept {
    switch (h.cursor->sub_step) {
    case 0u:
        h.setup_party(h.user, 0);
        h.cursor->sub_step = 1u;
        break;
    case 1u:
        if (h.vars->bytes[0] == 1u) {
            h.cursor->sub_step = 2u;
        }
        break;
    case 2u:
        if (!ops.camera_moving || ops.camera_moving(h.user) == 0u) {
            SpawnActorIfFree(h, ops, kActorMikbaA, kActorMikbaAMode);
            h.cursor->timer = kWaitTicks16;
            h.cursor->sub_step = kSubMikbaSpawnWait;
        }
        break;
    case kSubMikbaSpawnWait:
        if (TimerExpired(*h.cursor)) {
            h.cursor->sub_step = kSubMikbaScene;
            h.vars->bytes[0] = static_cast<u8>(h.vars->bytes[0] + 1u);
        }
        break;
    case kSubMikbaScene:
        if (h.vars->bytes[0] == kVarMikbaCue3) {
            h.run_scenario(h.user, kScenarioMikbaScene);
            h.setup_party(h.user, 1);
            h.cursor->sub_step = kSubMikbaSpawn2;
            h.vars->bytes[0] = static_cast<u8>(h.vars->bytes[0] + 1u);
        }
        break;
    case kSubMikbaSpawn2:
        if (h.vars->bytes[0] == kVarMikbaCue8) {
            SpawnActorIfFree(h, ops, kActorMikbaB, 0u);
            h.play_se(h.user, AreaSe(0u));
            h.cursor->timer = kWaitTicks12;
            h.cursor->sub_step = kSubMikbaDelay2;
        }
        break;
    case kSubMikbaDelay2:
        if (TimerExpired(*h.cursor)) {
            h.cursor->sub_step = kSubMikbaMsg;
            h.vars->bytes[0] = static_cast<u8>(h.vars->bytes[0] + 1u);
        }
        break;
    default:
        break;
    }
}

void StepMikbaOutro(Host& h) noexcept {
    switch (h.cursor->sub_step) {
    case kSubMikbaOutroStart:
        h.vars->bytes[0] = static_cast<u8>(h.vars->bytes[0] + 1u);
        h.setup_party(h.user, kPresetMikbaOutro);
        h.set_flag(h.user, kFlagMikbaDone);
        h.cursor->sub_step = kSubMikbaOutroFade;
        break;
    case kSubMikbaOutroFade:
        if (h.vars->bytes[0] == kVarMikbaCue1E) {
            h.set_ui_mode(h.user, kUiFadeOut);
            h.cursor->sub_step = kSubMikbaOutroWarp;
        }
        break;
    case kSubMikbaOutroWarp:
        if (h.window_busy(h.user) == 0u) {
            h.set_area_draw_flags(h.user, 0u);
            h.run_scenario(h.user, kScenarioMikbaOutro);
            h.area_change(h.user, static_cast<i32>(kAreaMikbaCheckpoint), TileCoord(kMikbaOutTileX),
                          TileCoord(kMikbaOutTileY), kAreaEntryLoad | kFacingDownRight);
            h.set_prev_selection(h.user, kSlotNone);
            h.cursor->timer = kWaitTicks120;
            h.cursor->sub_step = kSubMikbaOutroDone;
        }
        break;
    case kSubMikbaOutroDone:
        if (TimerExpired(*h.cursor)) {
            h.set_area_draw_flags(h.user, kAreaDrawAll);
            FinishScriptAndReset(h, true);
        }
        break;
    default:
        break;
    }
}

void StepMikbaLate(Host& h, const AdultMineOps& ops) noexcept {
    if (h.cursor->sub_step >= kSubMikbaOutroStart) {
        StepMikbaOutro(h);
        return;
    }
    switch (h.cursor->sub_step) {
    case kSubMikbaMsg:
        if (h.vars->bytes[0] == kVarMikbaCue17) {
            h.set_area_draw_flags(h.user, 0u);
            h.bgm_fade_out(h.user, h.bgm_id(h.user), static_cast<i32>(kBgmCueLevel), kBgmMikbaFadeTicks);
            WaitMessage(h, kMsgMikbaIntro, kSubMikbaReunion);
        }
        break;
    case kSubMikbaReunion:
        if (h.game_request(h.user) != kRequestMessage) {
            if (ops.setup_rei_reunion) ops.setup_rei_reunion(h.user);
            h.set_game_request(h.user, kRequestReiReunion);
            h.cursor->sub_step = kSubMikbaFormation;
        }
        break;
    case kSubMikbaFormation:
        if (h.game_request(h.user) == kRequestIdle) {
            h.set_game_request(h.user, 1u);
            if (ops.begin_formation_menu) ops.begin_formation_menu(h.user);
            h.cursor->sub_step = kSubMikbaBattle;
        }
        break;
    case kSubMikbaBattle:
        if (h.game_request(h.user) == kRequestIdle) {
            h.setup_party(h.user, 2);
            h.set_area_draw_flags(h.user, kAreaDrawAll);
            h.set_ui_mode(h.user, kUiFadeIn);
            h.battle_encounter(h.user, TileCoord(kMikbaTileX), TileCoord(kMikbaTileY), kEncounterMikba);
            h.cursor->sub_step = kSubMikbaScripted;
        }
        break;
    case kSubMikbaScripted:
        if (h.vars->bytes[0] == kVarMikbaCue1A) {
            h.battle_scripted(h.user, static_cast<i32>(kBattleMikba));
            h.cursor->sub_step = kSubMikbaPostBattle;
        }
        break;
    default:
        break;
    }
}

[[nodiscard]] AdultMineTriggerResult CheckHouseStepMark(i32 x, i32 y, u64 flags) noexcept {
    struct StepMark {
        i32 x;
        i32 y;
        u32 flag;
        u32 se;
    };
    constexpr auto kMarks = std::to_array<StepMark>({
        {0x1B, 0x11, kFlagHouseStep1, 1u},
        {0x16, 0x0D, kFlagHouseStep2, 2u},
        {0x11, 0x13, kFlagHouseStep3, 3u},
    });
    for (const StepMark& mark : kMarks) {
        if (x == mark.x && y == mark.y && !HasFlag(flags, mark.flag)) {
            return {true, false, AdultMineStep::Idle, 0u, 0u, true, mark.flag, mark.se};
        }
    }
    return {};
}

[[nodiscard]] AdultMineTriggerResult CheckHouseArrive(i32 x, i32 y, u64 flags, i8 current_step) noexcept {
    if (!HasFlag(flags, kFlagMcNeilRestDone) || HasFlag(flags, kFlagHouseMemoryDone)) return {};
    if (x == kHouseTriggerX && y <= kHouseTriggerMaxY && current_step != static_cast<i8>(AdultMineStep::HouseMemory)) {
        return {true, true, AdultMineStep::HouseMemory, kSubHouseTimer, kSubHouseExit, false, 0u, 0u};
    }
    if (const auto mark = CheckHouseStepMark(x, y, flags); mark.triggered) return mark;
    if (x == kHouseExitX && y == kHouseExitY) {
        return {true, true, AdultMineStep::HouseMemory, kSubHouseExit, 0u, false, 0u, kSeHouseExit};
    }
    return {};
}

[[nodiscard]] bool InRect(i32 x, i32 y, i32 x0, i32 x1, i32 y0, i32 y1) noexcept {
    return x >= x0 && x < x1 && y >= y0 && y < y1;
}

[[nodiscard]] bool IsEastwardFacing(u8 facing) noexcept {
    return facing != kFacingDownLeft && facing != kFacingLeft && facing != kFacingUpLeft;
}

} // namespace

usize ReplacePassportWithOldPassport(std::span<u8> vital_item_ids) noexcept {
    usize replaced = 0u;
    for (u8& id : vital_item_ids) {
        if (id == kItemPassport) {
            id = kItemOldPassport;
            ++replaced;
        }
    }
    return replaced;
}

AdultMineTriggerResult CheckAdultMineStep(u16 area_id, i32 tile_x, i32 tile_y, bool half_x, bool flag_wages_paid,
                                          bool flag_mine_departed) noexcept {
    if (area_id == kAreaDaunaMineAdult && half_x && tile_x == kWagesStepTileX &&
        (tile_y == kWagesStepTileY0 || tile_y == kWagesStepTileY1)) {
        if (!flag_wages_paid) return {true, true, AdultMineStep::MineWages, kSubWagesWarn, 0u, false, 0u, 0u};
        if (!flag_mine_departed) return {true, true, AdultMineStep::MineDeparture, 0u, 0u, false, 0u, 0u};
    }
    if (area_id == kAreaMountLevett && half_x && tile_x == kLevettStepTileX && tile_y >= kLevettStepMinY &&
        tile_y < kLevettStepMaxY) {
        return {true, false, AdultMineStep::Idle, 0u, 0u, true, kFlagMountLevettSeen, 0u};
    }
    return {};
}

[[nodiscard]] bool MatchArriveBox(u16 area_id, u16 target, i32 x, i32 y, i32 x0, i32 x1, i32 y0, i32 y1) noexcept {
    return area_id == target && InRect(x, y, x0, x1, y0, y1);
}

AdultMineTriggerResult CheckAdultMineArrive(u16 area_id, i32 tile_x, i32 tile_y, u8 facing, u64 flags,
                                            i8 current_step) noexcept {
    if (area_id == kAreaCedarWoodsHouseAfter) return CheckHouseArrive(tile_x, tile_y, flags, current_step);
    if (!HasFlag(flags, kFlagMineWagesStarted) && MatchArriveBox(area_id, kAreaDaunaMineAdult, tile_x, tile_y,
                                                                 kBoxWagesX0, kBoxWagesX1, kBoxWagesY0, kBoxWagesY1)) {
        return {true, true, AdultMineStep::MineWages, 0u, 0u, false, 0u, 0u};
    }
    if (HasFlag(flags, kFlagManorVisitStarted) && !HasFlag(flags, kFlagManorVisitDone) &&
        MatchArriveBox(area_id, kAreaFarm, tile_x, tile_y, kBoxManorX0, kBoxManorX1, kBoxManorY0, kBoxManorY1)) {
        return {true, true, AdultMineStep::ManorVisit, kPresetManorVisit, 0u, false, 0u, 0u};
    }
    if (!HasFlag(flags, kFlagOgreRoadDone) && IsEastwardFacing(facing) &&
        MatchArriveBox(area_id, kAreaOgreRoad, tile_x, tile_y, kBoxOgreX0, kBoxOgreX1, kBoxOgreY0, kBoxOgreY1)) {
        return {true, true, AdultMineStep::OgreRoad, 0u, 0u, false, 0u, 0u};
    }
    if (HasFlag(flags, kFlagSynCityDone) && !HasFlag(flags, kFlagMikbaDone) &&
        MatchArriveBox(area_id, kAreaMikbaCheckpoint, tile_x, tile_y, kBoxMikbaX0, kBoxMikbaX1, kBoxMikbaY0,
                       kBoxMikbaY1)) {
        return {true, true, AdultMineStep::MikbaFight, 0u, 0u, false, 0u, 0u};
    }
    return {};
}

void StepAdultMineLate(AdultMineStep step, Host& host, const AdultMineOps& ops) noexcept {
    switch (step) {
    case AdultMineStep::OgreRoad:
        ogre_road::StepOgreRoad(host, ops.ogre);
        break;
    case AdultMineStep::McNeilRest:
        StepMcNeilRest(host);
        break;
    case AdultMineStep::HouseMemory:
        StepHouseMemory(host, ops);
        break;
    case AdultMineStep::ManorVisit:
        StepManorVisit(host);
        break;
    case AdultMineStep::SynCity:
        StepSynCity(host, ops);
        break;
    case AdultMineStep::MikbaFight:
        if (host.cursor->sub_step <= kSubMikbaDelay2 || host.cursor->sub_step == kSubMikbaSpawnWait)
            StepMikbaEarly(host, ops);
        else
            StepMikbaLate(host, ops);
        break;
    default:
        break;
    }
}

void StepAdultMine(Host& host, const AdultMineOps& ops) noexcept {
    const auto step = static_cast<AdultMineStep>(host.cursor->step);
    if (step >= AdultMineStep::OgreRoad) {
        StepAdultMineLate(step, host, ops);
        return;
    }
    switch (step) {
    case AdultMineStep::Awakening:
        if (host.cursor->sub_step <= kSubAwakeningFadeOut)
            StepAwakeningEarly(host, ops);
        else
            StepAwakeningLate(host, ops);
        break;
    case AdultMineStep::EnterMine:
        StepEnterMine(host, ops);
        break;
    case AdultMineStep::MineDragon:
        mine_dragon::StepMineDragon(host, ops.dragon);
        break;
    case AdultMineStep::MineWages:
        StepMineWages(host, ops);
        break;
    case AdultMineStep::MineDeparture:
        StepMineDeparture(host, ops);
        break;
    default:
        break;
    }
}

} // namespace bof3::story::early_adult
