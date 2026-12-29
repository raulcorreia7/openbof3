// [bof3:story.area_callbacks] 1:1 custom area puzzles, switches, stealth, tide, elevators, and Deis room fade-in.
// Source: bof3-decomp src/overlays/area/area005..area198/

#include <bof3/story/areas/area.hpp>
#include <bof3/systems/core/dispatch_table.hpp>

#include <algorithm>
#include <array>

namespace bof3::story {
namespace {

using ::core::f32;
using ::core::i32;

constexpr u32 kEventCustomCallbackBase = 0x5000u;
constexpr u32 kEventDeisCornerFade = 0x5098u;
constexpr u32 kEventTidalQuake = 0x5107u;
constexpr u32 kEventContainerPortal = 0x5146u;
constexpr u32 kEventLoopElevatorWarp = 0x5186u;
constexpr u32 kEventManorAlarm = 0x5006u;
constexpr u32 kEventMineSpark = 0x5025u;
constexpr u32 kEventCatacombsDrop = 0x5056u;
constexpr u32 kEventLighthouseSwitch = 0x5077u;
constexpr u32 kEventContestRound = 0x5080u;
constexpr u32 kEventAngelSkyStep = 0x5082u;
constexpr u32 kEventFactoryGate = 0x5140u;
constexpr u32 kEventLockDoor = 0x5157u;
constexpr u32 kEventMyriaBeam = 0x5168u;
constexpr u32 kEventOasisRefill = 0x5150u;

constexpr u32 kAreaMcNeilRoof = 5u;
constexpr u32 kAreaMcNeilCourtyard = 6u;
constexpr u32 kAreaMcNeilHall = 7u;
constexpr u32 kAreaMcNeilCellar = 9u;
constexpr u32 kAreaWyndiaLower = 37u;
constexpr u32 kAreaWyndiaUpper = 38u;
constexpr u32 kAreaWyndiaBalcony = 47u;
constexpr u32 kAreaLighthouseOutside = 76u;
constexpr u32 kAreaAngelTowerOutside = 82u;
constexpr u32 kAreaAngelTowerUpper = 83u;
constexpr u32 kAreaDeisRoom = 98u;
constexpr u32 kAreaTidalCavesEntrance = 104u;
constexpr u32 kAreaRelayPointPortal = 112u;
constexpr u32 kAreaHiddenFactoryEntrance = 117u;
constexpr u32 kAreaHiddenFactoryRooms = 118u;
constexpr u32 kAreaFactoryOutsideSecond = 139u;
constexpr u32 kAreaFactoryBlockRoom = 140u;
constexpr u32 kAreaCaerXhanHoney = 147u;
constexpr u32 kAreaCaerXhanLock = 157u;
constexpr u32 kAreaMyriaMainHall = 168u;
constexpr u32 kAreaMyriaPlantRoom = 171u;
constexpr u32 kAreaLoopElevator = 186u;

constexpr u32 kBitGuardWatchX = 1u << 0u;
constexpr u32 kBitGuardWatchY = 1u << 1u;
constexpr u32 kBitPatrolWatchX = 1u << 3u;
constexpr u32 kBitPatrolWatchY = 1u << 4u;
constexpr u32 kBitDeisSceneFlag = 1u << 26u;
constexpr u32 kBitMasterDeis = 1u << 9u;
constexpr u32 kBitHideSeekComplete = 0x0Fu;
constexpr u64 kBitEventAngelMomo = 1ULL << 49u;
constexpr u64 kBitEventContainerPortal = 1ULL << 51u;
constexpr u64 kBitEventTideHigh = 1ULL << 7u;
constexpr u64 kBitEventTidalRingDone = 1ULL << 8u;
constexpr u64 kBitEventFactoryGate = 1ULL << 20u;
constexpr u32 kBitLighthouseCleared = 1u << 12u;

constexpr u8 kCharIdMomo = 3u;
constexpr u8 kFacingUpLeft = 0u;
constexpr u8 kFacingDownLeft = 6u;
constexpr u8 kFacingLeft = 7u;

constexpr u16 kDeisCornerStartX = 4u;
constexpr u16 kDeisCornerY = 5u;
constexpr u16 kDeisCornerCount = 4u;
constexpr u16 kDeisCornerCode = 0x50u;
constexpr u16 kDeisMoteRiseFrames = 64u;
constexpr u16 kDeisWallTriggerFrame = 91u;
constexpr u16 kDeisWallFadeBase = 90u;
constexpr u16 kDeisWallFadeScale = 4u;
constexpr u16 kDeisWallHoldFrames = 90u;
constexpr u16 kDeisMaxShade = 255u;
constexpr u16 kDeisReturnX = 56u;
constexpr u16 kDeisReturnY = 44u;
constexpr u8 kDeisMoteCap = 16u;
constexpr u8 kDeisMoteSpawnMask = 3u;
constexpr u8 kDeisModeWallFade = 3u;
constexpr i32 kDeisWallOtZ = 24;
constexpr u32 kDeisWallLayer = 3u;
constexpr f32 kDeisWallBaseX = 64.0f;
constexpr f32 kDeisWallStepX = 48.0f;
constexpr f32 kDeisWallTopY = 48.0f;
constexpr f32 kDeisWallBotY = 160.0f;

constexpr u16 kDaunaDebrisInitTimer = 16u;
constexpr u8 kDaunaMaxDebrisStage = 8u;
constexpr u32 kDaunaWorkerSparkMask = 3u;
constexpr u32 kDaunaWorkerHighVar = 0x14u;
constexpr u32 kDaunaWorkerHighTier = 3u;
constexpr i16 kRailCameraOffsetStep = 20;

constexpr u32 kTidalBattleMod = 5u;
constexpr u16 kTidalQuakeDuration = 60u;
constexpr u16 kTidalRingDoneTimer = 23u;
constexpr u16 kTidalRingCellX = 0x13u;
constexpr u16 kTidalRingCellY = 0x25u;
constexpr u16 kTidalRingPalette = 0x28u;
constexpr i16 kTidalShakeScale = 4;
constexpr u16 kTidalShakeMask = 3u;
constexpr u8 kTidalModeQuake = 3u;
constexpr u8 kTidalModeEnd = 4u;

constexpr i32 kContainerMinX = 68;
constexpr i32 kContainerSpan = 3;
constexpr i32 kContainerMinY = 42;
constexpr u16 kRelayPortalX = 12u;
constexpr u16 kRelayPortalY = 88u;

constexpr u16 kAngelMomoCellX = 9u;
constexpr u16 kAngelMomoCellY = 16u;
constexpr u16 kAngelMomoPalette = 0x20u;
constexpr u8 kAngelSkyMaxStep = 14u;

constexpr u16 kFactoryGateStepPx = 0x20u;
constexpr u16 kFactoryGateOpenPx = 0x100u;
constexpr u8 kFactoryGateStepOpenHold = 3u;
constexpr u8 kCaerXhanStepClosed = 4u;
constexpr u16 kLoopElevatorCountdown = 15u;
constexpr u16 kLoopElevatorUpWrapY = 0x4400u;
constexpr u16 kLoopElevatorUpResetY = 0x6200u;
constexpr u16 kLoopElevatorDownWrapY = 0x6C00u;
constexpr u16 kLoopElevatorDownResetY = 0x4E00u;
constexpr u16 kMyriaAfterUpX = 0x12u;
constexpr u16 kMyriaAfterUpY = 0x46u;
constexpr u16 kMyriaAfterDownX = 0x31u;
constexpr u16 kMyriaAfterDownY = 0x60u;
constexpr u8 kLoopDownStepStart = 10u;

constexpr u32 kCatacombsFirstFlag = 8u;
constexpr u32 kCatacombsSwapFlagA = 11u;
constexpr u32 kCatacombsSwapFlagB = 13u;
constexpr u8 kCatacombsMaxFlagScript = 8u;
constexpr u8 kCatacombsDropScript = 9u;
constexpr u16 kCatacombsPalette = 0x14u;

constexpr u8 kHideSeekMaxKidScript = 4u;

constexpr i32 kLighthouseSwitchAX = 22;
constexpr i32 kLighthouseSwitchAY = 18;
constexpr i32 kLighthouseSwitchBX = 34;
constexpr i32 kLighthouseSwitchBY = 26;
constexpr u16 kLighthousePalette = 0x1Cu;
constexpr u8 kLighthouseEnableScript = 3u;
constexpr u8 kLighthouseDisableScript = 4u;

constexpr u16 kWyndiaTeleporterPalette = 0x18u;

constexpr i32 kManorGuardRangeX = 6;
constexpr i32 kManorGuardRangeY = 6;

constexpr usize kDaunaDebrisHandlerCount = 9u;
constexpr usize kRailScriptHandlerCount = 11u;
constexpr usize kManorScriptHandlerCount = 4u;
constexpr usize kContestScriptHandlerCount = 4u;
constexpr usize kDeisMoteHandlerCount = 4u;
constexpr usize kTidalHandlerCount = 5u;
constexpr usize kTidalShakeOffsetCount = 4u;
constexpr usize kFactoryGateHandlerCount = 6u;

using AreaStepHandler = void (*)(AreaScriptContext&);

// --- Dauna Mine (AREA024..026) ---
void StepDaunaDebrisStart(AreaScriptContext& ctx) {
    ctx.puzzle.timer = kDaunaDebrisInitTimer;
    ctx.puzzle.mode = 1u;
}

void StepDaunaDebrisGlow(AreaScriptContext& ctx) {
    if (ctx.puzzle.timer > 0u) {
        --ctx.puzzle.timer;
    }
    if (ctx.puzzle.timer == 0u) {
        ctx.puzzle.mode = 2u;
    }
}

void StepDaunaDebrisBurst(AreaScriptContext& ctx) {
    if (ctx.puzzle.mode < kDaunaMaxDebrisStage) {
        ++ctx.puzzle.mode;
    }
    ctx.triggered_events.push_back(kEventCustomCallbackBase | ctx.area_id);
    ctx.EmitAction(AreaAction::Fx(ctx.area_id, AreaFxKind::DaunaDebris, ctx.puzzle.mode));
}

void TickDaunaMine(AreaScriptContext& ctx) {
    if (ctx.area_id == Id(Area::DaunaMineWhelp)) {
        constexpr std::array<AreaStepHandler, kDaunaDebrisHandlerCount> kHandlers{{
            StepDaunaDebrisStart,
            StepDaunaDebrisGlow,
            StepDaunaDebrisBurst,
            StepDaunaDebrisBurst,
            StepDaunaDebrisBurst,
            StepDaunaDebrisBurst,
            StepDaunaDebrisBurst,
            StepDaunaDebrisBurst,
            StepDaunaDebrisBurst,
        }};
        (void)DispatchByteFrom(kHandlers, 0u, ctx.puzzle.mode, ctx);
    } else if (ctx.area_id == Id(Area::DaunaMineWorker)) {
        if ((ctx.frame_count & kDaunaWorkerSparkMask) == 0u) {
            const u32 tier = ctx.puzzle.script_var_2 < kDaunaWorkerHighVar ? 1u : kDaunaWorkerHighTier;
            ctx.puzzle.sub_step = static_cast<u8>(tier);
            ctx.triggered_events.push_back(kEventMineSpark | tier);
            ctx.EmitAction(AreaAction::Fx(ctx.area_id, AreaFxKind::DaunaSpark, tier));
        }
    } else if (ctx.area_id == Id(Area::DaunaMineTrain)) {
        const bool watch_x = (ctx.puzzle.scene_flags_mask & (kBitGuardWatchX | kBitPatrolWatchX)) != 0u;
        const bool watch_y = (ctx.puzzle.scene_flags_mask & (kBitGuardWatchY | kBitPatrolWatchY)) != 0u;
        if ((watch_x && ctx.player_cell_x < kManorGuardRangeX) || (watch_y && ctx.player_cell_y < kManorGuardRangeY)) {
            ctx.puzzle.alarm_triggered = true;
            ctx.triggered_events.push_back(kEventManorAlarm);
            ctx.EmitAction(AreaAction::Alarm(ctx.area_id, 1u));
        }
    }
}

void ScriptDaunaMineRail(AreaScriptContext& ctx, u8 script_index) {
    constexpr std::array<AreaStepHandler, kRailScriptHandlerCount> kRailScripts{{
        [](AreaScriptContext& c) {
            c.puzzle.scene_flags_mask |= kBitGuardWatchY;
            c.puzzle.scene_flags_mask &= ~kBitGuardWatchX;
        },
        [](AreaScriptContext& c) { c.puzzle.scene_flags_mask &= ~kBitGuardWatchY; },
        [](AreaScriptContext& c) { c.puzzle.scene_flags_mask |= kBitGuardWatchX; },
        [](AreaScriptContext& c) { c.puzzle.scene_flags_mask &= ~kBitGuardWatchX; },
        [](AreaScriptContext& c) { c.puzzle.scene_flags_mask |= kBitPatrolWatchX; },
        [](AreaScriptContext& c) { c.puzzle.scene_flags_mask &= ~kBitPatrolWatchX; },
        [](AreaScriptContext& c) { c.puzzle.scene_flags_mask |= kBitPatrolWatchY; },
        [](AreaScriptContext& c) { c.puzzle.scene_flags_mask &= ~kBitPatrolWatchY; },
        [](AreaScriptContext& c) {
            c.puzzle.camera_offset_y -= kRailCameraOffsetStep;
            c.EmitAction(AreaAction::CameraRail(c.area_id, c.camera_pitch, c.camera_yaw, c.puzzle.camera_offset_y));
        },
        [](AreaScriptContext& c) {
            c.puzzle.camera_offset_y += kRailCameraOffsetStep;
            c.EmitAction(AreaAction::CameraRail(c.area_id, c.camera_pitch, c.camera_yaw, c.puzzle.camera_offset_y));
        },
        [](AreaScriptContext& c) {
            c.puzzle.camera_offset_y = 0;
            c.puzzle.alarm_triggered = false;
            c.EmitAction(AreaAction::CameraRail(c.area_id, c.camera_pitch, c.camera_yaw, 0));
        },
    }};
    (void)DispatchByteFrom(kRailScripts, 0u, script_index, ctx);
}

// --- McNeil Manor Stealth / Rooftop / Switches (AREA005..009) ---
void TickMcNeilManor(AreaScriptContext& ctx) {
    const bool watch_active =
        (ctx.puzzle.scene_flags_mask & (kBitGuardWatchX | kBitGuardWatchY | kBitPatrolWatchX | kBitPatrolWatchY)) != 0u;
    if (watch_active && ctx.player_cell_x <= kManorGuardRangeX && ctx.player_cell_y <= kManorGuardRangeY) {
        ctx.puzzle.alarm_triggered = true;
        ctx.triggered_events.push_back(kEventManorAlarm);
        ctx.EmitAction(AreaAction::Alarm(ctx.area_id, 0u));
    }
}

void ScriptMcNeilManor(AreaScriptContext& ctx, u8 script_index) {
    constexpr std::array<AreaStepHandler, kManorScriptHandlerCount> kManorScripts{{
        [](AreaScriptContext& c) { c.puzzle.scene_flags_mask |= kBitGuardWatchX; },
        [](AreaScriptContext& c) {
            c.puzzle.scene_flags_mask &= ~(kBitGuardWatchX | kBitGuardWatchY);
            c.puzzle.alarm_triggered = false;
        },
        [](AreaScriptContext& c) {
            c.puzzle.gate_open = !c.puzzle.gate_open;
            c.triggered_events.push_back(kEventCustomCallbackBase | c.area_id);
            c.EmitAction(AreaAction::Gate(c.area_id, c.puzzle.gate_open));
        },
        [](AreaScriptContext& c) {
            c.puzzle.gate_open = !c.puzzle.gate_open;
            c.triggered_events.push_back(kEventCustomCallbackBase | c.area_id);
            c.EmitAction(AreaAction::Gate(c.area_id, c.puzzle.gate_open));
        },
    }};
    (void)DispatchByteFrom(kManorScripts, 0u, script_index, ctx);
}

// --- Wyndia Catacombs & Hide & Seek (AREA037, 038, 047, 056, 100) ---
void ApplyCatacombsChoiceFlag(AreaScriptContext& ctx, u32 flag_bit) {
    const bool swapped = (flag_bit == kCatacombsSwapFlagA || flag_bit == kCatacombsSwapFlagB);
    const bool trigger_palette = swapped ? (ctx.puzzle.message_choice == 1u) : (ctx.puzzle.message_choice == 0u);
    const bool set_flag = swapped ? (ctx.puzzle.message_choice == 0u) : (ctx.puzzle.message_choice == 1u);
    const Cell pos{static_cast<u16>(std::max(0, ctx.player_cell_x)), static_cast<u16>(std::max(0, ctx.player_cell_y))};
    if (trigger_palette && ctx.player_cell_x >= 0 && ctx.player_cell_y >= 0) {
        SetCellPalette(ctx, pos.x, pos.y, kCatacombsPalette);
    }
    if (set_flag) {
        ctx.puzzle.scenario_flags_mask |= (1u << flag_bit);
        ctx.EmitAction(AreaAction::Flag(ctx.area_id, AreaFlagBank::Scenario, flag_bit, true));
    }
    if (ctx.puzzle.message_choice != 2u) {
        ctx.triggered_events.push_back(kEventCatacombsDrop | flag_bit);
        ctx.EmitAction(AreaAction::Switch(ctx.area_id, pos, flag_bit));
    }
}

void ScriptWyndiaArea(AreaScriptContext& ctx, u8 script_index) {
    if (ctx.area_id == Id(Area::WyndianCatacombs)) {
        if (script_index >= 2u && script_index <= kCatacombsMaxFlagScript) {
            ApplyCatacombsChoiceFlag(ctx, kCatacombsFirstFlag + static_cast<u32>(script_index - 2u));
        } else if (script_index == kCatacombsDropScript) {
            ctx.puzzle.step = 0u;
            ctx.triggered_events.push_back(kEventCatacombsDrop);
            ctx.EmitAction(AreaAction::Switch(ctx.area_id, Cell{}, 0u));
        }
        return;
    }
    if (ctx.area_id == Id(Area::WyndiaBasementTeleporter)) {
        if (script_index == 1u && ctx.player_cell_x >= 0 && ctx.player_cell_y >= 0) {
            const Cell pos{static_cast<u16>(ctx.player_cell_x), static_cast<u16>(ctx.player_cell_y)};
            SetCellPalette(ctx, pos.x, pos.y, kWyndiaTeleporterPalette);
            ctx.puzzle.portal_triggered = true;
            ctx.EmitAction(AreaAction::Switch(ctx.area_id, pos, 1u));
        }
        return;
    }
    // Wyndia Hide & Seek (area037/area038/area047): 4 kids found bits 0..3.
    if (script_index >= 1u && script_index <= kHideSeekMaxKidScript) {
        const u32 kid_bit = static_cast<u32>(script_index - 1u);
        ctx.puzzle.scenario_flags_mask |= (1u << kid_bit);
        ctx.EmitAction(AreaAction::Flag(ctx.area_id, AreaFlagBank::Scenario, kid_bit, true));
        if ((ctx.puzzle.scenario_flags_mask & kBitHideSeekComplete) == kBitHideSeekComplete) {
            ctx.puzzle.gate_open = true;
            ctx.triggered_events.push_back(kEventCustomCallbackBase | ctx.area_id);
            ctx.EmitAction(AreaAction::Gate(ctx.area_id, true));
        }
    }
}

// --- Contest of Champions Arena (AREA078..081) ---
void ScriptContestArena(AreaScriptContext& ctx, u8 script_index) {
    constexpr std::array<AreaStepHandler, kContestScriptHandlerCount> kContestScripts{{
        [](AreaScriptContext& c) {
            ++c.puzzle.step;
            c.puzzle.gate_open = true;
            c.triggered_events.push_back(kEventContestRound | c.puzzle.step);
            c.EmitAction(AreaAction::Gate(c.area_id, true));
            c.EmitAction(AreaAction::Fx(c.area_id, AreaFxKind::ContestRound, c.puzzle.step));
        },
        [](AreaScriptContext& c) {
            ++c.puzzle.step;
            c.puzzle.gate_open = true;
            c.triggered_events.push_back(kEventContestRound | c.puzzle.step);
            c.EmitAction(AreaAction::Gate(c.area_id, true));
            c.EmitAction(AreaAction::Fx(c.area_id, AreaFxKind::ContestRound, c.puzzle.step));
        },
        [](AreaScriptContext& c) {
            c.puzzle.gate_open = false;
            c.puzzle.scenario_flags_mask |= (1u << c.puzzle.step);
            c.triggered_events.push_back(kEventContestRound | c.puzzle.step);
            c.EmitAction(AreaAction::Gate(c.area_id, false));
            c.EmitAction(AreaAction::Flag(c.area_id, AreaFlagBank::Scenario, c.puzzle.step, true));
        },
        [](AreaScriptContext& c) {
            c.puzzle.gate_open = false;
            c.puzzle.scenario_flags_mask |= (1u << c.puzzle.step);
            c.triggered_events.push_back(kEventContestRound | c.puzzle.step);
            c.EmitAction(AreaAction::Gate(c.area_id, false));
            c.EmitAction(AreaAction::Flag(c.area_id, AreaFlagBank::Scenario, c.puzzle.step, true));
        },
    }};
    (void)DispatchByteFrom(kContestScripts, 0u, script_index, ctx);
}

// --- Lighthouse Gears / Switches (AREA076..077) ---
void ScriptLighthouse(AreaScriptContext& ctx, u8 script_index) {
    if (ctx.area_id != Id(Area::LighthouseInside)) {
        return;
    }
    if ((ctx.puzzle.scenario_flags_mask & kBitLighthouseCleared) != 0u) {
        return;
    }
    const Cell pos{static_cast<u16>(std::max(0, ctx.player_cell_x)), static_cast<u16>(std::max(0, ctx.player_cell_y))};
    if (script_index == 2u) {
        const bool match_a = (ctx.player_cell_x == kLighthouseSwitchAX && ctx.player_cell_y == kLighthouseSwitchAY);
        const bool match_b = (ctx.player_cell_x == kLighthouseSwitchBX && ctx.player_cell_y == kLighthouseSwitchBY);
        if (match_a || match_b) {
            ctx.puzzle.scene_mode = ctx.puzzle.scene_mode == 0u ? 1u : 0u;
            SetCellPalette(ctx, pos.x, pos.y, kLighthousePalette);
            ctx.triggered_events.push_back(kEventLighthouseSwitch | ctx.puzzle.scene_mode);
            ctx.EmitAction(AreaAction::Switch(ctx.area_id, pos, ctx.puzzle.scene_mode));
        }
    } else if (script_index == kLighthouseEnableScript) {
        ctx.puzzle.scene_mode = 1u;
        ctx.triggered_events.push_back(kEventLighthouseSwitch | 1u);
        ctx.EmitAction(AreaAction::Switch(ctx.area_id, pos, 1u));
    } else if (script_index == kLighthouseDisableScript) {
        ctx.puzzle.scene_mode = 0u;
        ctx.triggered_events.push_back(kEventLighthouseSwitch);
        ctx.EmitAction(AreaAction::Switch(ctx.area_id, pos, 0u));
    }
}

// --- Angel Tower Sky / Mirrors / Momo Statue (AREA082..085) ---
void TickAngelTower(AreaScriptContext& ctx) {
    if (ctx.area_id == kAreaAngelTowerOutside && ctx.puzzle.mode > 0u && ctx.puzzle.mode < kAngelSkyMaxStep) {
        ++ctx.puzzle.mode;
        ctx.triggered_events.push_back(kEventAngelSkyStep | ctx.puzzle.mode);
        ctx.EmitAction(AreaAction::Fx(ctx.area_id, AreaFxKind::AngelSky, ctx.puzzle.mode));
    }
}

void ScriptAngelTower(AreaScriptContext& ctx, u8 script_index) {
    if (ctx.area_id == Id(Area::AngelTowerLower) && script_index == 2u) {
        if (ctx.puzzle.leader_character_id == kCharIdMomo) {
            ctx.puzzle.event_flags_mask |= kBitEventAngelMomo;
            SetCellPalette(ctx, kAngelMomoCellX, kAngelMomoCellY, kAngelMomoPalette);
            ctx.puzzle.gate_open = true;
            ctx.triggered_events.push_back(kEventAngelSkyStep | kCharIdMomo);
            ctx.EmitAction(AreaAction::Flag(ctx.area_id, AreaFlagBank::Event, 49u, true));
            ctx.EmitAction(AreaAction::Gate(ctx.area_id, true));
        }
        return;
    }
    if (ctx.area_id == kAreaAngelTowerOutside && script_index == 1u) {
        ctx.puzzle.mode = 1u;
        ctx.triggered_events.push_back(kEventAngelSkyStep | 1u);
        ctx.EmitAction(AreaAction::Fx(ctx.area_id, AreaFxKind::AngelSky, 1u));
    }
}

// --- Deis Room Staged-Corner Fade-In Trigger (AREA098) ---
void EmitDeisWallQuads(AreaScriptContext& ctx, u8 shade) {
    if (ctx.prim_emitter == nullptr) {
        return;
    }
    for (u16 i = 0u; i < kDeisCornerCount; ++i) {
        const f32 x0 = kDeisWallBaseX + static_cast<f32>(i) * kDeisWallStepX;
        const f32 x1 = x0 + kDeisWallStepX;
        const std::array<PsxVertex, kPsxQuadVertexCount> quad{{
            {.position = {x0, kDeisWallTopY, 0.0f}, .r = shade, .g = shade, .b = shade},
            {.position = {x1, kDeisWallTopY, 0.0f}, .r = shade, .g = shade, .b = shade},
            {.position = {x0, kDeisWallBotY, 0.0f}, .r = shade, .g = shade, .b = shade},
            {.position = {x1, kDeisWallBotY, 0.0f}, .r = shade, .g = shade, .b = shade},
        }};
        ctx.prim_emitter->EmitPolyG4(quad, kDeisWallOtZ, kDeisWallLayer, true, PsxAbrMode::Additive, true);
    }
}

void StepDeisMoteStart(AreaScriptContext& ctx) {
    ctx.puzzle.deis_mote_active_count = 0u;
    ctx.puzzle.deis_mote_hold_latched = false;
    ctx.puzzle.deis_mote_fall_latched = false;
    ctx.puzzle.screen_x = kDeisMoteRiseFrames;
    ctx.puzzle.screen_y = 0u;
    ctx.puzzle.mode = 1u;
}

void StepDeisMoteRise(AreaScriptContext& ctx) {
    ++ctx.puzzle.screen_y;
    if ((ctx.puzzle.screen_x & kDeisMoteSpawnMask) == 0u && ctx.puzzle.deis_mote_active_count < kDeisMoteCap) {
        ++ctx.puzzle.deis_mote_active_count;
    }
    if (ctx.puzzle.screen_x > 0u) {
        --ctx.puzzle.screen_x;
    }
    if (ctx.puzzle.screen_x == 0u) {
        ctx.puzzle.deis_mote_hold_latched = true;
        ctx.puzzle.timer = 0u;
        ctx.puzzle.mode = 2u;
    }
}

void StepDeisMoteWall(AreaScriptContext& ctx) {
    ++ctx.puzzle.screen_y;
    if (ctx.puzzle.screen_y >= kDeisWallTriggerFrame) {
        const u32 raw_fade = static_cast<u32>(ctx.puzzle.screen_y - kDeisWallFadeBase) * kDeisWallFadeScale;
        ctx.puzzle.deis_wall_fade = static_cast<u8>(std::min<u32>(kDeisMaxShade, raw_fade));
        EmitDeisWallQuads(ctx, ctx.puzzle.deis_wall_fade);
        ctx.triggered_events.push_back(kEventDeisCornerFade | ctx.puzzle.deis_wall_fade);
        ctx.EmitAction(AreaAction::Fx(ctx.area_id, AreaFxKind::DeisWallFade, ctx.puzzle.deis_wall_fade));
    }
    if (ctx.puzzle.deis_mote_active_count > 0u) {
        --ctx.puzzle.deis_mote_active_count;
        ctx.puzzle.deis_mote_fall_latched = true;
    }
    if (ctx.puzzle.deis_mote_active_count == 0u) {
        ctx.puzzle.screen_x = kDeisWallHoldFrames;
        ctx.puzzle.mode = kDeisModeWallFade;
    }
}

void StepDeisMoteWallFade(AreaScriptContext& ctx) {
    ++ctx.puzzle.screen_y;
    if (ctx.puzzle.screen_y >= kDeisWallTriggerFrame) {
        const u32 raw_fade = static_cast<u32>(ctx.puzzle.screen_y - kDeisWallFadeBase) * kDeisWallFadeScale;
        ctx.puzzle.deis_wall_fade = static_cast<u8>(std::min<u32>(kDeisMaxShade, raw_fade));
        EmitDeisWallQuads(ctx, ctx.puzzle.deis_wall_fade);
        ctx.EmitAction(AreaAction::Fx(ctx.area_id, AreaFxKind::DeisWallFade, ctx.puzzle.deis_wall_fade));
    }
    if (ctx.puzzle.screen_x > 0u) {
        --ctx.puzzle.screen_x;
    }
    if (ctx.puzzle.screen_x == 0u) {
        ctx.puzzle.mode = 0u;
    }
}

void EnterDeisRoom(AreaScriptContext& ctx) {
    // Retail Area_DeisInitCells: marks 4 staged corner cells (4..7, 5) with code 0x50.
    ctx.puzzle.deis_corner_codes = static_cast<u8>(kDeisCornerCount);
    for (u16 i = 0u; i < kDeisCornerCount; ++i) {
        SetCellPalette(ctx, static_cast<u16>(kDeisCornerStartX + i), kDeisCornerY, kDeisCornerCode);
    }
    StepDeisMoteStart(ctx);
}

void TickDeisRoom(AreaScriptContext& ctx) {
    constexpr std::array<AreaStepHandler, kDeisMoteHandlerCount> kDeisMoteHandlers{{
        StepDeisMoteStart,
        StepDeisMoteRise,
        StepDeisMoteWall,
        StepDeisMoteWallFade,
    }};
    (void)DispatchByteFrom(kDeisMoteHandlers, 0u, ctx.puzzle.mode, ctx);
}

void ScriptDeisRoom(AreaScriptContext& ctx, u8 script_index) {
    if (script_index == 1u) {
        ctx.puzzle.masters_met_mask |= kBitMasterDeis;
        ctx.EmitAction(AreaAction::Flag(ctx.area_id, AreaFlagBank::Master, 9u, true));
        if (ctx.puzzle.message_choice == 0u) {
            ctx.puzzle.script_var_1 = 0u;
        } else {
            ctx.puzzle.scene_flags_mask |= kBitDeisSceneFlag;
            ctx.puzzle.script_var_1 = 1u;
            ctx.EmitAction(AreaAction::Flag(ctx.area_id, AreaFlagBank::Scene, 26u, true));
        }
    } else if (script_index == 2u) {
        ctx.puzzle.pending_warp_area = kAreaDeisRoom;
        ctx.puzzle.pending_warp_cell = Cell{kDeisReturnX, kDeisReturnY};
        ctx.triggered_events.push_back(kEventDeisCornerFade);
        ctx.EmitAction(AreaAction::Warp(kAreaDeisRoom, Cell{kDeisReturnX, kDeisReturnY}));
    }
}

// --- Tidal Caves Tide / Switches (AREA104, 106, 107) ---
void StepTidalWaitBattle(AreaScriptContext& ctx) {
    if (ctx.puzzle.battle_active) {
        ctx.puzzle.mode = 1u;
    }
}

void StepTidalCheckCount(AreaScriptContext& ctx) {
    if (!ctx.puzzle.battle_active) {
        ctx.puzzle.mode = (ctx.puzzle.battle_count % kTidalBattleMod) == 0u ? 2u : 0u;
    }
}

void StepTidalWaitInputToggle(AreaScriptContext& ctx) {
    if (ctx.puzzle.input_held) {
        ctx.puzzle.tide_high = !ctx.puzzle.tide_high;
        ctx.puzzle.event_flags_mask ^= kBitEventTideHigh;
        ctx.puzzle.timer = kTidalQuakeDuration;
        ctx.puzzle.mode = kTidalModeQuake;
        ctx.triggered_events.push_back(kEventTidalQuake | (ctx.puzzle.tide_high ? 1u : 0u));
        ctx.EmitAction(AreaAction::Flag(ctx.area_id, AreaFlagBank::Event, 7u, ctx.puzzle.tide_high));
        ctx.EmitAction(AreaAction::Quake(ctx.area_id, ctx.puzzle.tide_high, ctx.puzzle.camera_offset_y));
    }
}

void StepTidalQuake(AreaScriptContext& ctx) {
    constexpr std::array<i16, kTidalShakeOffsetCount> kShakeOffsets{{0, 1, 0, -1}};
    if (ctx.puzzle.timer > 0u) {
        --ctx.puzzle.timer;
    }
    if (ctx.puzzle.timer == 0u) {
        ctx.puzzle.camera_offset_y = 0;
        ctx.puzzle.mode = kTidalModeEnd;
    } else {
        const i16 step = kShakeOffsets[ctx.puzzle.timer & kTidalShakeMask];
        ctx.puzzle.camera_offset_y = static_cast<i16>(ctx.puzzle.camera_offset_y + step * kTidalShakeScale);
        ctx.EmitAction(AreaAction::Quake(ctx.area_id, ctx.puzzle.tide_high, ctx.puzzle.camera_offset_y));
    }
}

void StepTidalEnd(AreaScriptContext& ctx) {
    ctx.puzzle.mode = 0u;
}

void TickTidalCaves(AreaScriptContext& ctx) {
    if (ctx.area_id == Id(Area::TidalCavesInnerTidal)) {
        constexpr std::array<AreaStepHandler, kTidalHandlerCount> kTidalHandlers{{
            StepTidalWaitBattle,
            StepTidalCheckCount,
            StepTidalWaitInputToggle,
            StepTidalQuake,
            StepTidalEnd,
        }};
        (void)DispatchByteFrom(kTidalHandlers, 0u, ctx.puzzle.mode, ctx);
    } else if (ctx.area_id == Id(Area::TidalCavesInner) && ctx.puzzle.timer > 0u) {
        ++ctx.puzzle.timer;
        if (ctx.puzzle.timer == kTidalRingDoneTimer) {
            ctx.puzzle.event_flags_mask |= kBitEventTidalRingDone;
            SetCellPalette(ctx, kTidalRingCellX, kTidalRingCellY, kTidalRingPalette);
            ctx.puzzle.timer = 0u;
            ctx.triggered_events.push_back(kEventTidalQuake);
            ctx.EmitAction(AreaAction::Flag(ctx.area_id, AreaFlagBank::Event, 8u, true));
            ctx.EmitAction(AreaAction::Quake(ctx.area_id, ctx.puzzle.tide_high, 0));
        }
    }
}

// --- Factory Cranes / Conveyors / Shutters (AREA117, 118, 139, 140) ---
void StepFactoryGateOpen(AreaScriptContext& ctx) {
    ctx.puzzle.screen_y = static_cast<u16>(ctx.puzzle.screen_y + kFactoryGateStepPx);
    if (ctx.puzzle.screen_y >= kFactoryGateOpenPx) {
        ctx.puzzle.screen_y = kFactoryGateOpenPx;
        ctx.puzzle.gate_open = true;
        ctx.puzzle.step = kFactoryGateStepOpenHold;
        ctx.triggered_events.push_back(kEventFactoryGate | 1u);
        ctx.EmitAction(AreaAction::Gate(ctx.area_id, true));
    }
}

void StepFactoryGateClose(AreaScriptContext& ctx) {
    ctx.puzzle.screen_y =
        ctx.puzzle.screen_y > kFactoryGateStepPx ? static_cast<u16>(ctx.puzzle.screen_y - kFactoryGateStepPx) : 0u;
    if (ctx.puzzle.screen_y == 0u) {
        ctx.puzzle.gate_open = false;
        ctx.puzzle.step = 1u;
        ctx.triggered_events.push_back(kEventFactoryGate);
        ctx.EmitAction(AreaAction::Gate(ctx.area_id, false));
    }
}

void StepFactoryGateWaitFlag(AreaScriptContext& ctx) {
    if ((ctx.puzzle.event_flags_mask & kBitEventFactoryGate) != 0u) {
        ctx.puzzle.step = 2u;
    }
}

void StepFactoryGateNoop(AreaScriptContext&) {}

void TickFactoryArea(AreaScriptContext& ctx) {
    if (ctx.area_id == kAreaFactoryBlockRoom || ctx.area_id == kAreaHiddenFactoryRooms ||
        ctx.area_id == kAreaFactoryOutsideSecond) {
        constexpr std::array<AreaStepHandler, kFactoryGateHandlerCount> kFactoryGateHandlers{{
            StepFactoryGateWaitFlag,
            StepFactoryGateNoop,
            StepFactoryGateOpen,
            StepFactoryGateNoop,
            StepFactoryGateClose,
            StepFactoryGateWaitFlag,
        }};
        (void)DispatchByteFrom(kFactoryGateHandlers, 0u, ctx.puzzle.step, ctx);
    }
}

void ScriptFactoryArea(AreaScriptContext& ctx, u8 script_index) {
    if (script_index == 1u) {
        ctx.puzzle.event_flags_mask |= kBitEventFactoryGate;
        ctx.puzzle.step = 2u;
        ctx.EmitAction(AreaAction::Flag(ctx.area_id, AreaFlagBank::Event, 20u, true));
    } else if (script_index == 2u) {
        ctx.puzzle.crane_active = !ctx.puzzle.crane_active;
        ctx.triggered_events.push_back(kEventFactoryGate | (ctx.puzzle.crane_active ? 2u : 0u));
        ctx.EmitAction(AreaAction::Crane(ctx.area_id, ctx.puzzle.crane_active));
    }
}

// --- Container Yard Portal Trigger (AREA146) ---
void TickContainerYard(AreaScriptContext& ctx) {
    const bool valid_x = (ctx.player_cell_x >= kContainerMinX && ctx.player_cell_x < kContainerMinX + kContainerSpan);
    const bool valid_y = (ctx.player_cell_y >= kContainerMinY && ctx.player_cell_y < kContainerMinY + kContainerSpan);
    const bool valid_facing = (ctx.puzzle.facing == kFacingUpLeft || ctx.puzzle.facing == kFacingDownLeft ||
                               ctx.puzzle.facing == kFacingLeft);
    if (ctx.puzzle.cell_type == 1u && (ctx.puzzle.event_flags_mask & kBitEventContainerPortal) != 0u && valid_x &&
        valid_y && valid_facing) {
        ctx.puzzle.script_var_0 = 0u;
        ctx.puzzle.portal_triggered = true;
        ctx.puzzle.pending_warp_area = kAreaRelayPointPortal;
        ctx.puzzle.pending_warp_cell = Cell{kRelayPortalX, kRelayPortalY};
        ctx.triggered_events.push_back(kEventContainerPortal);
        ctx.EmitAction(AreaAction::Warp(kAreaRelayPointPortal, Cell{kRelayPortalX, kRelayPortalY}));
    }
}

// --- Caer Xhan / Myria Station Teleporters & Loop Elevator (AREA147..149, 157, 168, 171, 186) ---
void TickCaerXhanMyria(AreaScriptContext& ctx) {
    if (ctx.area_id == kAreaLoopElevator) {
        if (ctx.puzzle.step == 0u) {
            if (ctx.puzzle.screen_y == kLoopElevatorUpWrapY) {
                ctx.puzzle.screen_y = kLoopElevatorUpResetY;
            }
            if (ctx.puzzle.timer > 0u) {
                --ctx.puzzle.timer;
                if (ctx.puzzle.timer == 0u) {
                    ctx.puzzle.timer = kLoopElevatorCountdown;
                    ctx.puzzle.step = 1u;
                }
            }
        } else if (ctx.puzzle.step == 1u && ctx.puzzle.timer > 0u) {
            --ctx.puzzle.timer;
            if (ctx.puzzle.timer == 0u) {
                ctx.puzzle.pending_warp_area = Id(Area::MyriaAfterSamples);
                ctx.puzzle.pending_warp_cell = Cell{kMyriaAfterUpX, kMyriaAfterUpY};
                ctx.puzzle.step = 0u;
                ctx.triggered_events.push_back(kEventLoopElevatorWarp | 1u);
                ctx.EmitAction(AreaAction::Warp(Id(Area::MyriaAfterSamples), Cell{kMyriaAfterUpX, kMyriaAfterUpY}));
            }
        } else if (ctx.puzzle.step == kLoopDownStepStart) {
            if (ctx.puzzle.screen_y == kLoopElevatorDownWrapY) {
                ctx.puzzle.screen_y = kLoopElevatorDownResetY;
            }
            if (ctx.puzzle.timer > 0u) {
                --ctx.puzzle.timer;
                if (ctx.puzzle.timer == 0u) {
                    ctx.puzzle.timer = kLoopElevatorCountdown;
                    ctx.puzzle.step = kLoopDownStepStart + 1u;
                }
            }
        } else if (ctx.puzzle.step == kLoopDownStepStart + 1u && ctx.puzzle.timer > 0u) {
            --ctx.puzzle.timer;
            if (ctx.puzzle.timer == 0u) {
                ctx.puzzle.pending_warp_area = Id(Area::MyriaAfterSamples);
                ctx.puzzle.pending_warp_cell = Cell{kMyriaAfterDownX, kMyriaAfterDownY};
                ctx.puzzle.step = 0u;
                ctx.triggered_events.push_back(kEventLoopElevatorWarp | 2u);
                ctx.EmitAction(AreaAction::Warp(Id(Area::MyriaAfterSamples), Cell{kMyriaAfterDownX, kMyriaAfterDownY}));
            }
        }
        return;
    }

    if (ctx.area_id == kAreaCaerXhanLock || ctx.area_id == kAreaMyriaMainHall || ctx.area_id == kAreaCaerXhanHoney ||
        ctx.area_id == Id(Area::CaerXhanLift) || ctx.area_id == Id(Area::CaerXhanLiftRide) ||
        ctx.area_id == kAreaMyriaPlantRoom) {
        if (ctx.puzzle.step == 2u) {
            ctx.puzzle.gate_open = true;
            ctx.triggered_events.push_back(ctx.area_id == kAreaMyriaMainHall ? kEventMyriaBeam : kEventLockDoor);
            ctx.EmitAction(AreaAction::Gate(ctx.area_id, true));
            ctx.EmitAction(AreaAction::Fx(
                ctx.area_id, ctx.area_id == kAreaMyriaMainHall ? AreaFxKind::MyriaBeam : AreaFxKind::LockDoor, 1u));
        } else if (ctx.puzzle.step == kCaerXhanStepClosed) {
            ctx.puzzle.gate_open = false;
            ctx.EmitAction(AreaAction::Gate(ctx.area_id, false));
        }
    }
}

void ScriptCaerXhanMyria(AreaScriptContext& ctx, u8 script_index) {
    if (ctx.area_id == kAreaLoopElevator) {
        ctx.puzzle.step = script_index == 2u ? kLoopDownStepStart : 0u;
        ctx.puzzle.timer = kLoopElevatorCountdown;
        return;
    }
    if (script_index == 1u) {
        ctx.puzzle.step = 2u;
        ctx.puzzle.gate_open = true;
        ctx.EmitAction(AreaAction::Gate(ctx.area_id, true));
    } else if (script_index == 2u) {
        ctx.puzzle.step = kCaerXhanStepClosed;
        ctx.puzzle.gate_open = false;
        ctx.EmitAction(AreaAction::Gate(ctx.area_id, false));
    }
}

// --- Oasis / Manmo (AREA150, 196) ---
void EnterDesertLandmark(AreaScriptContext& ctx) {
    if (ctx.area_id == Id(Area::Oasis)) {
        ctx.desert_nav.water = kDesert.initial_water;
        ctx.desert_nav.oasis_returned = true;
        ctx.triggered_events.push_back(kEventOasisRefill);
        ctx.EmitAction(AreaAction::Oasis(ctx.area_id, ctx.desert_nav.water));
    } else if (ctx.area_id == Id(Area::DesertManmo)) {
        ctx.desert_nav.manmo_triggered = true;
        ctx.EmitAction(AreaAction::Battle(ctx.area_id, Id(Encounter::Manmo)));
    }
}

} // namespace

bool HasCustomAreaCallback(u32 area_id) noexcept {
    switch (area_id) {
    case kAreaMcNeilRoof:
    case kAreaMcNeilCourtyard:
    case kAreaMcNeilHall:
    case kAreaMcNeilCellar:
    case Id(Area::DaunaMineWhelp):
    case Id(Area::DaunaMineWorker):
    case Id(Area::DaunaMineTrain):
    case kAreaWyndiaLower:
    case kAreaWyndiaUpper:
    case kAreaWyndiaBalcony:
    case Id(Area::WyndianCatacombs):
    case Id(Area::WyndiaBasementTeleporter):
    case kAreaLighthouseOutside:
    case Id(Area::LighthouseInside):
    case Id(Area::ContestOuter):
    case Id(Area::ContestFirstFight):
    case Id(Area::ContestGarrFight):
    case Id(Area::ContestEmitaiFight):
    case kAreaAngelTowerOutside:
    case kAreaAngelTowerUpper:
    case Id(Area::AngelTowerLower):
    case Id(Area::AngelTowerGarrFight):
    case kAreaDeisRoom:
    case kAreaTidalCavesEntrance:
    case Id(Area::TidalCavesInner):
    case Id(Area::TidalCavesInnerTidal):
    case kAreaHiddenFactoryEntrance:
    case kAreaHiddenFactoryRooms:
    case kAreaFactoryOutsideSecond:
    case kAreaFactoryBlockRoom:
    case Id(Area::ContainerYard):
    case kAreaCaerXhanHoney:
    case Id(Area::CaerXhanLift):
    case Id(Area::CaerXhanLiftRide):
    case Id(Area::Oasis):
    case kAreaCaerXhanLock:
    case kAreaMyriaMainHall:
    case kAreaMyriaPlantRoom:
    case kAreaLoopElevator:
    case Id(Area::DesertManmo):
        return true;
    default:
        return false;
    }
}

void OnCustomAreaEnter(AreaScriptContext& ctx) {
    if (ctx.area_id == kAreaDeisRoom) {
        EnterDeisRoom(ctx);
    } else if (ctx.area_id == Id(Area::Oasis) || ctx.area_id == Id(Area::DesertManmo)) {
        EnterDesertLandmark(ctx);
    } else if (ctx.area_id == kAreaLoopElevator) {
        ctx.puzzle.timer = kLoopElevatorCountdown;
    }
}

void OnCustomAreaTick(AreaScriptContext& ctx) {
    switch (ctx.area_id) {
    case Id(Area::DaunaMineWhelp):
    case Id(Area::DaunaMineWorker):
    case Id(Area::DaunaMineTrain):
        TickDaunaMine(ctx);
        break;
    case kAreaMcNeilRoof:
    case kAreaMcNeilCourtyard:
    case kAreaMcNeilHall:
    case kAreaMcNeilCellar:
        TickMcNeilManor(ctx);
        break;
    case kAreaAngelTowerOutside:
    case kAreaAngelTowerUpper:
    case Id(Area::AngelTowerLower):
    case Id(Area::AngelTowerGarrFight):
        TickAngelTower(ctx);
        break;
    case kAreaDeisRoom:
        TickDeisRoom(ctx);
        break;
    case kAreaTidalCavesEntrance:
    case Id(Area::TidalCavesInner):
    case Id(Area::TidalCavesInnerTidal):
        TickTidalCaves(ctx);
        break;
    case kAreaHiddenFactoryEntrance:
    case kAreaHiddenFactoryRooms:
    case kAreaFactoryOutsideSecond:
    case kAreaFactoryBlockRoom:
        TickFactoryArea(ctx);
        break;
    case Id(Area::ContainerYard):
        TickContainerYard(ctx);
        break;
    case kAreaCaerXhanHoney:
    case Id(Area::CaerXhanLift):
    case Id(Area::CaerXhanLiftRide):
    case kAreaCaerXhanLock:
    case kAreaMyriaMainHall:
    case kAreaMyriaPlantRoom:
    case kAreaLoopElevator:
        TickCaerXhanMyria(ctx);
        break;
    default:
        break;
    }
}

u8 RunCustomAreaScript(AreaScriptContext& ctx, u8 script_index) {
    switch (ctx.area_id) {
    case Id(Area::DaunaMineTrain):
        ScriptDaunaMineRail(ctx, script_index);
        break;
    case kAreaMcNeilRoof:
    case kAreaMcNeilCourtyard:
    case kAreaMcNeilHall:
    case kAreaMcNeilCellar:
        ScriptMcNeilManor(ctx, script_index);
        break;
    case kAreaWyndiaLower:
    case kAreaWyndiaUpper:
    case kAreaWyndiaBalcony:
    case Id(Area::WyndianCatacombs):
    case Id(Area::WyndiaBasementTeleporter):
        ScriptWyndiaArea(ctx, script_index);
        break;
    case Id(Area::ContestOuter):
    case Id(Area::ContestFirstFight):
    case Id(Area::ContestGarrFight):
    case Id(Area::ContestEmitaiFight):
        ScriptContestArena(ctx, script_index);
        break;
    case kAreaLighthouseOutside:
    case Id(Area::LighthouseInside):
        ScriptLighthouse(ctx, script_index);
        break;
    case kAreaAngelTowerOutside:
    case kAreaAngelTowerUpper:
    case Id(Area::AngelTowerLower):
    case Id(Area::AngelTowerGarrFight):
        ScriptAngelTower(ctx, script_index);
        break;
    case kAreaDeisRoom:
        ScriptDeisRoom(ctx, script_index);
        break;
    case kAreaHiddenFactoryEntrance:
    case kAreaHiddenFactoryRooms:
    case kAreaFactoryOutsideSecond:
    case kAreaFactoryBlockRoom:
        ScriptFactoryArea(ctx, script_index);
        break;
    case kAreaCaerXhanHoney:
    case Id(Area::CaerXhanLift):
    case Id(Area::CaerXhanLiftRide):
    case kAreaCaerXhanLock:
    case kAreaMyriaMainHall:
    case kAreaMyriaPlantRoom:
    case kAreaLoopElevator:
        ScriptCaerXhanMyria(ctx, script_index);
        break;
    default:
        break;
    }
    return ctx.result_facing;
}

} // namespace bof3::story
