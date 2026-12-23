#include "scena10_thieves_tomb.hpp"

namespace bof3::story::early_adult {
namespace {

using namespace domain::scenario;

constexpr u32 kFlagBitMask = 63u;
constexpr u8 kSubPartsShopFadeOut = 20u;
constexpr u8 kSubPartsShopOpen = 21u;
constexpr u8 kSubPartsShopWarp = 22u;
constexpr u8 kSubPartsShopFadeIn = 23u;
constexpr u8 kSubPartsShopDone = 24u;
constexpr u8 kSubPartsDepartCheck = 30u;
constexpr u8 kSubPartsDepartWarp = 31u;
constexpr u8 kSubPartsSpawn = 3u;
constexpr u8 kSubPartsCheck = 4u;
constexpr u8 kSubPartsRetry = 5u;
constexpr u8 kSubPartsAdvance = 6u;
constexpr u8 kSubPartsDockDone = 10u;
constexpr u8 kSubAnglerFade = 0u;
constexpr u8 kSubAnglerDive = 1u;
constexpr u8 kSubAnglerEncounter = 2u;
constexpr u8 kSubAnglerWaitRise = 3u;
constexpr u8 kSubAnglerRise = 4u;
constexpr u8 kSubAnglerMsg = 5u;
constexpr u8 kSubAnglerBattle = 6u;
constexpr u8 kSubAnglerScripted = 7u;
constexpr u8 kSubAnglerWarpBack = 8u;
constexpr u8 kSubAnglerWaitWindow = 9u;
constexpr u8 kSubAnglerFinish = 10u;
constexpr u8 kSubTidalWaitCam = 3u;
constexpr u8 kSubTidalFinish = 4u;
constexpr u8 kSubGaistPrompt = 5u;
constexpr u8 kSubGaistAccept = 8u;
constexpr u8 kSubGaistShow = 10u;
constexpr u8 kSubGaistClose = 11u;
constexpr u8 kSubGaistMidStart = 15u;
constexpr u8 kSubGaistMidSpawn = 16u;
constexpr u8 kSubGaistMidWait = 17u;
constexpr u8 kSubGaistMidDraw = 18u;
constexpr u8 kSubGaistMidBattle = 19u;
constexpr u8 kSubGaistMidDone = 20u;
constexpr u8 kSubGaistOutroWarp = 21u;
constexpr u8 kSubGaistOutroFadeIn = 22u;
constexpr u8 kSubGaistOutroWait = 23u;
constexpr u8 kSubGaistOutroSpawn = 24u;
constexpr u8 kSubGaistOutroDone = 25u;

constexpr i32 kShopMapX = 0x280000;
constexpr i32 kShopMapY = 0x220000;
constexpr i32 kBeachDepartX = 0x380000;
constexpr i32 kBeachDepartY = 0x2C8000;
constexpr i32 kBeachAnglerX = 0x198000;
constexpr i32 kBeachAnglerY = 0x188000;
constexpr i32 kAnglerEncounterX = 0x220000;
constexpr i32 kAnglerEncounterY = 0x1A8000;
constexpr i32 kAnglerEncounterId = 0x24;
constexpr i32 kAnglerBgmFadeTicks = 0x20;
constexpr i32 kAnglerDiveDelta = -5;
constexpr i32 kAnglerDiveBound = -0x280;
constexpr i32 kAnglerRiseDelta = 10;
constexpr u32 kSeAnglerBattle = 7u;
constexpr u16 kTidalWaitTicks = 30u;
constexpr u32 kEventTidalClear = 0x4Fu;
constexpr u16 kGaistLongWaitTicks = 180u;
constexpr i32 kGaistEncounterId = 0x23;
constexpr i32 kGaistCliffHalfX = 63;
constexpr i32 kGaistCliffHalfY = 233;
constexpr u8 kPrevGaistCliff = 0x49u;
constexpr u8 kActorTypePartsNpc = 0x5Eu;
constexpr u8 kActorTypeGaistIntro = 0x43u;
constexpr u8 kActorTypeGaistOutro = 0x6Bu;
constexpr u16 kGameFlagGaistClear = 0x10u;
constexpr u32 kFlagGarrGateDone = 0x33u;
constexpr u8 kGarrGateAltSub = 0x23u;
constexpr u8 kGarrGateNoGarrSub = 0x10u;
constexpr i32 kPresetPartsDockDone = 3;
constexpr i32 kPresetPartsHandIn = 4;
constexpr i32 kPresetPartsNoReady = 7;
constexpr i32 kPresetPartsReady = 8;
constexpr i32 kPresetGaistMid = 5;
constexpr i32 kPresetGaistAccept = 4;
constexpr i32 kPresetGaistDecline = 3;
constexpr i32 kScenarioGaistAccept = 3;
constexpr u8 kVarPartsDepartCue = 14u;
constexpr u8 kVarPartsRetryCue = 20u;
constexpr u8 kVarAnglerCue1F = 0x1Fu;
constexpr u8 kVarAnglerCue20 = 0x20u;
constexpr u8 kVarAnglerCue21 = 0x21u;
constexpr u8 kVarAnglerCue23 = 0x23u;
constexpr u8 kVarAnglerCue24 = 0x24u;
constexpr u8 kVarAnglerCue28 = 0x28u;
constexpr u8 kVarGaistInit = 10u;
constexpr u8 kVarGaistCue0C = 0x0Cu;
constexpr u8 kVarGaistCue0E = 0x0Eu;
constexpr u8 kVarGaistCue13 = 0x13u;

[[nodiscard]] bool HasFlag(u64 flags, u32 bit) noexcept {
    return ((flags >> (bit & kFlagBitMask)) & 1u) != 0u;
}

[[nodiscard]] bool TimerExpired(Cursor& cursor) noexcept {
    const u16 prev = cursor.timer;
    cursor.timer = static_cast<u16>(prev - 1u);
    return prev == 0u;
}

[[nodiscard]] bool StockMeetsThreshold(const ThievesTombOps& ops, void* user) noexcept {
    if (!ops.part_count) return false;
    ShipPartsStock stock{};
    for (usize i = 0u; i < kShipPartSlotCount; ++i) {
        stock.counts[i] = ops.part_count(user, i);
    }
    return stock.HasEnoughParts();
}

void StepShipPartsShop(Host& h) noexcept {
    switch (h.cursor->sub_step) {
    case kSubPartsShopFadeOut:
        h.set_ui_mode(h.user, kUiFadeOut);
        h.cursor->sub_step = kSubPartsShopOpen;
        break;
    case kSubPartsShopOpen:
        if (h.window_busy(h.user) == 0u) {
            h.set_area_draw_flags(h.user, 0u);
            h.run_scenario(h.user, 0);
            h.set_game_request(h.user, kGameModeShop);
            h.cursor->sub_step = kSubPartsShopWarp;
        }
        break;
    case kSubPartsShopWarp:
        if (h.game_request(h.user) == kRequestIdle) {
            h.area_change(h.user, static_cast<i32>(kAreaUrkanTapaWorldMap), kShopMapX, kShopMapY, kFacingUp);
            h.set_request_type(h.user, kSlotNone);
            h.set_entry_mode(h.user, kSlotNone);
            h.cursor->sub_step = kSubPartsShopFadeIn;
        }
        break;
    case kSubPartsShopFadeIn:
        if (h.game_request(h.user) == kRequestIdle) {
            h.set_area_draw_flags(h.user, kAreaDrawAll);
            h.set_ui_mode(h.user, kUiFadeIn);
            h.cursor->sub_step = kSubPartsShopDone;
        }
        break;
    case kSubPartsShopDone:
        if (h.window_busy(h.user) == 0u) {
            h.set_flag(h.user, kFlagPartsShopDone);
            h.set_area_draw_flags(h.user, kAreaDrawAll);
            h.clear_script(h.user);
            ReturnToStart(h);
        }
        break;
    default:
        break;
    }
}

void StepShipPartsDeparture(Host& h) noexcept {
    if (h.cursor->sub_step == kSubPartsDepartCheck) {
        if (h.test_flag(h.user, kFlagPartsReady) == 0u) {
            h.setup_party(h.user, kPresetPartsNoReady);
            h.clear_script(h.user);
            ReturnToStart(h);
        } else {
            h.setup_party(h.user, kPresetPartsReady);
            h.cursor->sub_step = kSubPartsDepartWarp;
        }
    } else if (h.cursor->sub_step == kSubPartsDepartWarp && h.vars->bytes[0] == kVarPartsDepartCue) {
        h.set_flag(h.user, kFlagPartsDeparture);
        h.area_change(h.user, static_cast<i32>(kAreaSteelBeach), kBeachDepartX, kBeachDepartY, kFacingLeft);
        h.vars->bytes[0] = 0u;
        h.clear_script(h.user);
        ReturnToStart(h);
    }
}

void StepShipPartsCheck(Host& h, const ThievesTombOps& ops) noexcept {
    const u8 slot = ops.active_cam_slot ? ops.active_cam_slot(h.user) : kSlotNone;
    const u8 flags = (ops.spawned_flags && slot != kSlotNone) ? ops.spawned_flags(h.user, slot) : 0u;
    if ((flags & kActorInUse) != 0u) return;
    if (StockMeetsThreshold(ops, h.user)) {
        if (ops.clear_part_stock) ops.clear_part_stock(h.user);
        h.setup_party(h.user, kPresetPartsHandIn);
        h.set_flag(h.user, kFlagPartsHandedIn);
        h.cursor->sub_step = kSubPartsAdvance;
    } else {
        h.vars->bytes[0] = kVarPartsRetryCue;
        h.cursor->sub_step = kSubPartsRetry;
    }
}

void StepShipParts(Host& h, const ThievesTombOps& ops) noexcept {
    if (h.cursor->sub_step >= kSubPartsDepartCheck) {
        StepShipPartsDeparture(h);
        return;
    }
    if (h.cursor->sub_step >= kSubPartsShopFadeOut) {
        StepShipPartsShop(h);
        return;
    }
    switch (h.cursor->sub_step) {
    case kSubPartsSpawn:
        if (h.game_request(h.user) != kRequestMessage) {
            const u8 slot = h.find_free_spawned(h.user);
            if (ops.set_active_cam_slot) ops.set_active_cam_slot(h.user, slot);
            if (slot != kSlotNone && ops.spawn_typed_actor) {
                ops.spawn_typed_actor(h.user, slot, kActorTypePartsNpc, 0u, 0u);
            }
            h.cursor->sub_step = kSubPartsCheck;
        }
        break;
    case kSubPartsCheck:
        StepShipPartsCheck(h, ops);
        break;
    case kSubPartsAdvance:
        if (h.vars->bytes[0] == 0u) {
            h.cursor->step = static_cast<i8>(ThievesTombChapterStep::SeaVoyage);
            h.cursor->sub_step = 0u;
        }
        break;
    case kSubPartsDockDone:
        h.setup_party(h.user, kPresetPartsDockDone);
        h.set_flag(h.user, kFlagDockDone);
        h.clear_script(h.user);
        ReturnToStart(h);
        break;
    default:
        break;
    }
}

void StepAnglerLate(Host& h, const ThievesTombOps& ops) noexcept {
    switch (h.cursor->sub_step) {
    case kSubAnglerMsg:
        if (h.vars->bytes[0] == kVarAnglerCue23) {
            WaitMessage(h, ops.angler_message ? ops.angler_message(h.user) : 0u, kSubAnglerBattle);
        }
        break;
    case kSubAnglerBattle:
        if (h.vars->bytes[0] == kVarAnglerCue24) {
            h.play_se(h.user, AreaSe(kSeAnglerBattle));
            h.battle_scripted(h.user, static_cast<i32>(kBattleAngler));
            h.cursor->sub_step = kSubAnglerScripted;
        }
        break;
    case kSubAnglerWarpBack:
        h.set_flag(h.user, kFlagAnglerDone);
        h.area_change(h.user, static_cast<i32>(kAreaSteelBeach), kBeachAnglerX, kBeachAnglerY,
                      kAreaEntryLoad | kFacingDownLeft);
        h.vars->bytes[0] = kVarAnglerCue28;
        h.cursor->sub_step = kSubAnglerWaitWindow;
        break;
    case kSubAnglerWaitWindow:
        if (h.window_busy(h.user) == 0u) h.cursor->sub_step = kSubAnglerFinish;
        break;
    case kSubAnglerFinish:
        if (h.vars->bytes[0] == 0u) {
            h.clear_script(h.user);
            ReturnToStart(h);
        }
        break;
    default:
        break;
    }
}

void AdjustCameraZ(Host& h, const ThievesTombOps& ops, i32 delta, i32 bound, bool dive) noexcept {
    i32 cur = 0;
    if (ops.camera_offset_z) {
        cur = ops.camera_offset_z(h.user);
    } else if (!dive) {
        cur = -delta;
    }
    const i32 next = cur + delta;
    if (ops.set_camera_offset_z) ops.set_camera_offset_z(h.user, next);
    if (dive && next <= bound) {
        h.seq_stop(h.user, 0, 0);
        if (ops.set_area_draw_mode) ops.set_area_draw_mode(h.user, 1u);
        h.cursor->sub_step = kSubAnglerEncounter;
    } else if (!dive && next >= bound) {
        h.cursor->sub_step = kSubAnglerMsg;
    }
}

void StepAnglerFight(Host& h, const ThievesTombOps& ops) noexcept {
    if (h.cursor->sub_step >= kSubAnglerMsg) {
        StepAnglerLate(h, ops);
        return;
    }
    switch (h.cursor->sub_step) {
    case kSubAnglerFade:
        if (h.vars->bytes[0] == kVarAnglerCue1F) {
            h.bgm_fade_out(h.user, h.bgm_id(h.user), static_cast<i32>(kBgmCueLevel), kAnglerBgmFadeTicks);
            h.cursor->sub_step = kSubAnglerDive;
        }
        break;
    case kSubAnglerDive:
        AdjustCameraZ(h, ops, kAnglerDiveDelta, kAnglerDiveBound, true);
        break;
    case kSubAnglerEncounter:
        if (h.vars->bytes[0] == kVarAnglerCue20) {
            h.battle_encounter(h.user, kAnglerEncounterX, kAnglerEncounterY, kAnglerEncounterId);
            h.cursor->sub_step = kSubAnglerWaitRise;
        }
        break;
    case kSubAnglerWaitRise:
        if (h.vars->bytes[0] == kVarAnglerCue21) h.cursor->sub_step = kSubAnglerRise;
        break;
    case kSubAnglerRise:
        AdjustCameraZ(h, ops, kAnglerRiseDelta, 0, false);
        break;
    default:
        break;
    }
}

void StepTidalCavesLate(Host& h, const ThievesTombOps& ops) noexcept {
    if (h.cursor->sub_step == kSubTidalWaitCam) {
        if (!ops.camera_moving || ops.camera_moving(h.user) == 0u) {
            if (ops.set_area_scene_mode) ops.set_area_scene_mode(h.user, 2u);
            h.cursor->timer = kTidalWaitTicks;
            h.cursor->sub_step = kSubTidalFinish;
        }
    } else if (h.cursor->sub_step == kSubTidalFinish && TimerExpired(*h.cursor)) {
        h.clear_script(h.user);
        ReturnToStart(h);
    }
}

void StepTidalCaves(Host& h, const ThievesTombOps& ops) noexcept {
    if (h.cursor->sub_step >= kSubTidalWaitCam) {
        StepTidalCavesLate(h, ops);
        return;
    }
    if (h.cursor->sub_step == 0u) {
        WaitMessage(h, kMsgTidalCavesIntro, 1u);
    } else if (h.cursor->sub_step == 1u) {
        if (h.game_request(h.user) != kRequestMessage && (!ops.pad_held || ops.pad_held(h.user) != 0u)) {
            h.setup_party(h.user, 0);
            h.cursor->timer = kTidalWaitTicks;
            if (ops.set_camera_shaking) ops.set_camera_shaking(h.user, 1u);
            h.cursor->sub_step = 2u;
        }
    } else if (h.cursor->sub_step == 2u && TimerExpired(*h.cursor)) {
        if (ops.clear_event_flag) ops.clear_event_flag(h.user, kEventTidalClear);
        if (ops.set_area_scene_mode) ops.set_area_scene_mode(h.user, 1u);
        if (ops.set_camera_shaking) ops.set_camera_shaking(h.user, 0u);
        h.cursor->sub_step = kSubTidalWaitCam;
    }
}

void StepGaistMid(Host& h, const ThievesTombOps& ops) noexcept {
    switch (h.cursor->sub_step) {
    case kSubGaistMidStart:
        h.vars->bytes[0] = kVarGaistInit;
        h.setup_party(h.user, kPresetGaistMid);
        h.cursor->sub_step = kSubGaistMidSpawn;
        break;
    case kSubGaistMidSpawn:
        if (h.vars->bytes[0] == kVarGaistCue0E) {
            const u8 slot = h.find_free_spawned(h.user);
            if (slot != kSlotNone && ops.spawn_typed_actor) {
                ops.spawn_typed_actor(h.user, slot, kActorTypeGaistIntro, 0u, 0u);
            }
            h.cursor->timer = kGaistLongWaitTicks;
            h.cursor->sub_step = kSubGaistMidWait;
        }
        break;
    case kSubGaistMidWait:
        if (TimerExpired(*h.cursor)) {
            h.cursor->timer = 1u;
            h.vars->bytes[0] = static_cast<u8>(h.vars->bytes[0] + 1u);
            h.cursor->sub_step = kSubGaistMidDraw;
        }
        break;
    case kSubGaistMidDraw:
        if (TimerExpired(*h.cursor)) {
            if (ops.set_area_draw_mode) ops.set_area_draw_mode(h.user, 1u);
            h.vars->bytes[0] = static_cast<u8>(h.vars->bytes[0] + 1u);
            h.cursor->sub_step = kSubGaistMidBattle;
        }
        break;
    case kSubGaistMidBattle:
        if (h.vars->bytes[0] == kVarGaistCue13) {
            const i32 px = ops.lead_pos_x ? ops.lead_pos_x(h.user) : 0;
            const i32 py = ops.lead_pos_y ? ops.lead_pos_y(h.user) : 0;
            h.battle_encounter(h.user, px, py, kGaistEncounterId);
            h.battle_scripted(h.user, static_cast<i32>(kBattleGaist));
            h.cursor->sub_step = kSubGaistMidDone;
        }
        break;
    default:
        break;
    }
}

void StepGaistOutro(Host& h, const ThievesTombOps& ops) noexcept {
    switch (h.cursor->sub_step) {
    case kSubGaistOutroWarp:
        h.set_flag(h.user, kFlagGaistWon);
        h.area_change(h.user, static_cast<i32>(kAreaCliffGaist), TileHalfCoord(kGaistCliffHalfX),
                      TileHalfCoord(kGaistCliffHalfY), kFacingLeft);
        h.set_request_type(h.user, kSlotNone);
        h.set_entry_mode(h.user, kSlotNone);
        h.set_prev_selection(h.user, kPrevGaistCliff);
        h.vars->bytes[0] = 0u;
        h.cursor->sub_step = kSubGaistOutroFadeIn;
        break;
    case kSubGaistOutroFadeIn:
        if (h.window_busy(h.user) == 0u) {
            h.set_area_draw_flags(h.user, kAreaDrawAll);
            h.set_ui_mode(h.user, kUiFadeIn);
            h.cursor->sub_step = kSubGaistOutroWait;
        }
        break;
    case kSubGaistOutroWait:
        if (h.window_busy(h.user) == 0u) h.cursor->sub_step = kSubGaistOutroSpawn;
        break;
    case kSubGaistOutroSpawn:
        if (h.vars->bytes[0] == kVarGaistCue0C) {
            const u8 slot = h.find_free_spawned(h.user);
            if (slot != kSlotNone && ops.spawn_typed_actor) {
                ops.spawn_typed_actor(h.user, slot, kActorTypeGaistOutro, 0u, 0u);
            }
            h.cursor->sub_step = kSubGaistOutroDone;
        }
        break;
    case kSubGaistOutroDone:
        if (h.vars->bytes[0] == 0u) {
            h.set_flag(h.user, kFlagGaistComplete);
            h.clear_script(h.user);
            ReturnToStart(h);
        }
        break;
    default:
        break;
    }
}

void StepGaistDuel(Host& h, const ThievesTombOps& ops) noexcept {
    if (h.cursor->sub_step >= kSubGaistOutroWarp) {
        StepGaistOutro(h, ops);
        return;
    }
    if (h.cursor->sub_step >= kSubGaistMidStart) {
        StepGaistMid(h, ops);
        return;
    }
    switch (h.cursor->sub_step) {
    case kSubGaistPrompt:
        if (h.game_request(h.user) != kRequestMessage) {
            h.set_flag(h.user, kFlagGaistPromptDone);
            h.set_game_flags(h.user, static_cast<u16>(h.game_flags(h.user) & static_cast<u16>(~kGameFlagGaistClear)));
            h.setup_party(h.user, kPresetGaistDecline);
            h.vars->bytes[0] = 0u;
            h.clear_script(h.user);
            ReturnToStart(h);
        }
        break;
    case kSubGaistAccept:
        if (h.game_request(h.user) != kRequestMessage) {
            h.set_script(h.user);
            h.set_flag(h.user, kFlagGaistAccepted);
            h.set_game_flags(h.user, static_cast<u16>(h.game_flags(h.user) & static_cast<u16>(~kGameFlagGaistClear)));
            h.scenario_dispatch(h.user, kScenarioGaistAccept);
            h.setup_party(h.user, kPresetGaistAccept);
            ReturnToStart(h);
        }
        break;
    case kSubGaistShow:
        WaitMessage(h, kMsgGaistPrompt, kSubGaistClose);
        break;
    case kSubGaistClose:
        if (h.game_request(h.user) != kRequestMessage) {
            h.clear_script(h.user);
            ReturnToStart(h);
        }
        break;
    default:
        break;
    }
}

} // namespace

bool ShipPartsStock::HasEnoughParts() const noexcept {
    for (usize i = 0u; i < kShipPartSlotCount; ++i) {
        if (counts[i] < kRequiredShipParts[i]) return false;
    }
    return true;
}

u8 ShipPartsStock::FirstPartCount() const noexcept {
    for (u8 count : counts) {
        if (count != 0u) return count;
    }
    return 0u;
}

void ShipPartsStock::ConsumeAll() noexcept {
    counts = {};
}

GarrGateResult EvaluateGarrGate(bool has_garr, u64 flags) noexcept {
    if (!has_garr) {
        return {true, false, ThievesTombChapterStep::Idle, 0u, 0u, kGarrGateNoGarrSub};
    }
    if (!HasFlag(flags, kFlagGaistComplete) && !HasFlag(flags, kFlagGarrGateDone)) {
        return {true, true, ThievesTombChapterStep::TowerEntry, kGarrGateAltSub, kFlagGarrGateDone, 0u};
    }
    return {};
}

void StepThievesTombChapter(Host& host, const ThievesTombOps& ops) noexcept {
    switch (static_cast<ThievesTombChapterStep>(host.cursor->step)) {
    case ThievesTombChapterStep::ShipParts:
        StepShipParts(host, ops);
        break;
    case ThievesTombChapterStep::AnglerFight:
        StepAnglerFight(host, ops);
        break;
    case ThievesTombChapterStep::TidalCaves:
        StepTidalCaves(host, ops);
        break;
    case ThievesTombChapterStep::GaistDuel:
        StepGaistDuel(host, ops);
        break;
    case ThievesTombChapterStep::GarrFlashback:
    case ThievesTombChapterStep::DeisMeeting:
    case ThievesTombChapterStep::GuildDock:
    case ThievesTombChapterStep::SeaVoyage:
    case ThievesTombChapterStep::ZigVoyage:
    case ThievesTombChapterStep::CaveTrigger:
    case ThievesTombChapterStep::TowerEntry:
        host.clear_script(host.user);
        ReturnToStart(host);
        break;
    case ThievesTombChapterStep::Idle:
    default:
        break;
    }
}

} // namespace bof3::story::early_adult
