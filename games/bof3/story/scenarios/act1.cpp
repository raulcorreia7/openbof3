// [bof3:dauna_mine] Clean-room Dauna Mine prologue scenario logic (SCENA00 / AREA024).
#include <bof3/story/scenarios/scenario.hpp>

namespace bof3::story {
namespace {

// Retail Act 1 Dauna Mine area IDs (SCENA00).
constexpr u32 kAreaDaunaMineEntrance = 23u;
constexpr u32 kAreaDaunaMineWhelp = 24u;
constexpr u32 kAreaDaunaMineWorker = 25u;
constexpr u32 kAreaDaunaMineTrain = 26u;
constexpr u32 kAreaCedarWoodsWake = 27u;

// Dauna Mine prologue trigger cells and step constants (SCENA00).
constexpr u16 kWhelpCrystalTriggerX = 99u;
constexpr u16 kWhelpCrystalTriggerY = 20u;
constexpr u16 kWhelpExitTriggerX = 52u;
constexpr u16 kWhelpExitTriggerY = 67u;
constexpr u16 kTrainDerailTriggerX = 16u;
constexpr u16 kTrainDerailTriggerY = 48u;

constexpr u16 kCageWaitTicks = 60u;
constexpr u16 kCageEscapeTimeoutTicks = 900u;
constexpr u8 kCageRockInputsRequired = 31u;
constexpr u8 kCageRockDecayTicks = 21u;
constexpr u32 kInputDirectionalMask = 0x0Fu;

constexpr u32 kFlagWhelpAwakened = 0x0001u;
constexpr u32 kFlagGaryMoguDefeated = 0x0002u;
constexpr u32 kFlagMineEscaped = 0x0003u;
constexpr u32 kFlagTrainDerailed = 0x0004u;

constexpr u32 kBgmMineTheme = 2u;
constexpr u32 kSeCageRattle = 3u;
constexpr u32 kBossGaryMoguEncounter = 1u;
constexpr u32 kMinersEncounter = 2u;
constexpr u32 kPartyPresetWhelpSolo = 6u;
constexpr u16 kFloorCharPaletteId = 20u;

constexpr u8 kStepMineIntro = 1u;
constexpr u8 kStepWhelpAwaken = 2u;
constexpr u8 kStepWorkerEscape = 3u;
constexpr u8 kStepTrainCageEscape = 4u;

constexpr u8 kCageSubWait = 3u;
constexpr u8 kCageSubPrompt = 4u;
constexpr u8 kCageSubRock = 5u;
constexpr u8 kCageSubDerail = 6u;
constexpr u8 kCageVarFadeIn = 0x10u;
constexpr u8 kCageVarReady = 0x11u;
constexpr u8 kCageVarRocking = 0x12u;
constexpr u8 kCageVarDerailed = 0x13u;
constexpr u32 kCedarWakeSpawnX = 10u;
constexpr u32 kCedarWakeSpawnY = 10u;
constexpr i32 kProbeTriggerTrain = 3;

void Scena00Init(ScenarioHost& host) {
    host.state.scenario_id = static_cast<u8>(kScenarioIdDaunaMine);
    host.state.step = kStepMineIntro;
    host.state.sub_step = 0u;
    host.state.timer = 0u;
    host.state.script_vars.fill(0u);
    host.state.script_active = true;
    host.Emit(ScenarioAction{.kind = ScenarioAction::Kind::PlayBgm, .param_a = kBgmMineTheme});
}

void StepCageRock(ScenarioHost& host) {
    auto& st = host.state;
    if ((st.pressed_mask & kInputDirectionalMask) != 0u) {
        st.script_vars[0] = 0u;
        ++st.script_vars[1];
        host.Emit(ScenarioAction{.kind = ScenarioAction::Kind::ShakeCamera, .param_a = 1u});
    } else {
        ++st.script_vars[0];
        if (st.script_vars[0] >= kCageRockDecayTicks) {
            st.script_vars[0] = 0u;
            st.script_vars[1] = 0u;
        }
    }
    if (st.timer > 0u) {
        --st.timer;
    }
    if (st.script_vars[1] >= kCageRockInputsRequired || st.timer == 0u) {
        st.script_vars[2] = kCageVarDerailed;
        st.sub_step = kCageSubDerail;
        st.timer = 0u;
    }
}

void StepCageDerail(ScenarioHost& host) {
    auto& st = host.state;
    host.SetFlag(kFlagTrainDerailed, true);
    host.Emit(ScenarioAction{.kind = ScenarioAction::Kind::FadeOut});
    host.Emit(ScenarioAction{
        .kind = ScenarioAction::Kind::WarpArea,
        .area_id = kAreaCedarWoodsWake,
        .param_a = kCedarWakeSpawnX,
        .param_b = kCedarWakeSpawnY,
    });
    host.Emit(ScenarioAction{
        .kind = ScenarioAction::Kind::AdvanceScenario,
        .param_a = kScenarioIdCedarWoods,
    });
    st.script_active = false;
    st.step = 0u;
    st.sub_step = 0u;
}

void RunCageEscapeStep(ScenarioHost& host) {
    auto& st = host.state;
    switch (st.sub_step) {
    case 0u:
        if (st.timer > 0u) {
            --st.timer;
            return;
        }
        st.script_vars[2] = kCageVarFadeIn;
        host.Emit(ScenarioAction{.kind = ScenarioAction::Kind::FadeIn});
        host.Emit(ScenarioAction{.kind = ScenarioAction::Kind::PlaySe, .param_a = kSeCageRattle});
        st.timer = kCageWaitTicks;
        st.sub_step = kCageSubWait;
        break;
    case kCageSubWait:
        if (st.timer > 0u) {
            --st.timer;
            return;
        }
        st.script_vars[2] = kCageVarReady;
        st.timer = kCageEscapeTimeoutTicks;
        st.sub_step = kCageSubPrompt;
        break;
    case kCageSubPrompt:
        if (st.timer > 0u) {
            --st.timer;
        }
        if ((st.pressed_mask & kInputDirectionalMask) != 0u || st.timer == 0u) {
            st.script_vars[0] = 0u;
            st.script_vars[1] = 0u;
            st.script_vars[2] = kCageVarRocking;
            host.Emit(ScenarioAction{.kind = ScenarioAction::Kind::ShakeCamera, .param_a = 1u});
            st.timer = kCageEscapeTimeoutTicks;
            st.sub_step = kCageSubRock;
        }
        break;
    case kCageSubRock:
        StepCageRock(host);
        break;
    case kCageSubDerail:
        StepCageDerail(host);
        break;
    default:
        break;
    }
}

void Scena00DispatchState(ScenarioHost& host, u8 step) {
    auto& st = host.state;
    switch (step) {
    case kStepMineIntro:
        if (st.sub_step == 0u) {
            host.Emit(ScenarioAction{
                .kind = ScenarioAction::Kind::WarpArea,
                .area_id = kAreaDaunaMineWhelp,
                .param_a = kWhelpCrystalTriggerX,
                .param_b = kWhelpCrystalTriggerY,
            });
            host.Emit(ScenarioAction{
                .kind = ScenarioAction::Kind::RequestMessage, .area_id = kAreaDaunaMineWhelp, .param_a = 1u});
            st.sub_step = 1u;
        } else if (!st.message_busy) {
            st.step = kStepWhelpAwaken;
            st.sub_step = 0u;
        }
        break;
    case kStepWhelpAwaken:
        if (st.sub_step == 0u) {
            host.SetFlag(kFlagWhelpAwakened, true);
            if (host.prim_emitter != nullptr) {
                host.prim_emitter->CellSetPalette(kWhelpCrystalTriggerX, kWhelpCrystalTriggerY, kFloorCharPaletteId);
                host.prim_emitter->CellSetPalette(static_cast<u16>(kWhelpCrystalTriggerX + 1u), kWhelpCrystalTriggerY,
                                                  kFloorCharPaletteId);
            }
            host.Emit(ScenarioAction{
                .kind = ScenarioAction::Kind::SetCellPalette,
                .param_a = kWhelpCrystalTriggerX,
                .param_b = kWhelpCrystalTriggerY,
                .param_c = kFloorCharPaletteId,
            });
            host.Emit(ScenarioAction{
                .kind = ScenarioAction::Kind::StartBattle,
                .area_id = kAreaDaunaMineWhelp,
                .param_a = kBossGaryMoguEncounter,
            });
            st.sub_step = 1u;
        } else if (!st.battle_busy) {
            host.SetFlag(kFlagGaryMoguDefeated, true);
            host.Emit(ScenarioAction{.kind = ScenarioAction::Kind::SetupParty, .param_a = kPartyPresetWhelpSolo});
            st.script_active = false;
            st.step = 0u;
            st.sub_step = 0u;
        }
        break;
    case kStepWorkerEscape:
        if (st.sub_step == 0u) {
            host.Emit(ScenarioAction{
                .kind = ScenarioAction::Kind::StartBattle,
                .area_id = kAreaDaunaMineWorker,
                .param_a = kMinersEncounter,
            });
            st.sub_step = 1u;
        } else if (!st.battle_busy) {
            host.SetFlag(kFlagMineEscaped, true);
            host.Emit(ScenarioAction{
                .kind = ScenarioAction::Kind::WarpArea,
                .area_id = kAreaDaunaMineTrain,
                .param_a = kTrainDerailTriggerX,
                .param_b = kTrainDerailTriggerY,
            });
            st.step = kStepTrainCageEscape;
            st.sub_step = 0u;
        }
        break;
    case kStepTrainCageEscape:
        RunCageEscapeStep(host);
        break;
    default:
        break;
    }
}

void Scena00Frame(ScenarioHost& host) {
    ++host.state.frame_count;
    if (host.state.step != 0u) {
        Scena00DispatchState(host, host.state.step);
    }
}

struct DaunaMineProbeTrigger {
    u32 area_id;
    u32 cleared_flag;
    u16 x;
    u16 y;
    u8 step;
    i32 result;
};

constexpr std::array<DaunaMineProbeTrigger, 4> kDaunaMineTriggers{{
    {kAreaDaunaMineEntrance, 0u, kWhelpCrystalTriggerX, kWhelpCrystalTriggerY, kStepMineIntro, 0},
    {kAreaDaunaMineWhelp, kFlagGaryMoguDefeated, kWhelpCrystalTriggerX, kWhelpCrystalTriggerY, kStepWhelpAwaken, 1},
    {kAreaDaunaMineWorker, kFlagMineEscaped, kWhelpExitTriggerX, kWhelpExitTriggerY, kStepWorkerEscape, 2},
    {kAreaDaunaMineTrain, kFlagTrainDerailed, kTrainDerailTriggerX, kTrainDerailTriggerY, kStepTrainCageEscape,
     kProbeTriggerTrain},
}};

i32 Scena00ProbePosition(ScenarioHost& host, u16 x, u16 y) {
    for (const auto& trig : kDaunaMineTriggers) {
        if (host.state.area_id != trig.area_id || x != trig.x || y != trig.y) {
            continue;
        }
        if (trig.cleared_flag != 0u && host.TestFlag(trig.cleared_flag)) {
            continue;
        }
        host.state.step = trig.step;
        host.state.sub_step = 0u;
        host.state.script_active = true;
        return trig.result;
    }
    return -1;
}

} // namespace

ScenarioProgram MakeScena00Program() noexcept {
    return ScenarioProgram{
        .scenario_id = kScenarioIdDaunaMine,
        .name = "scena00",
        .on_init = Scena00Init,
        .on_frame = Scena00Frame,
        .probe_position = Scena00ProbePosition,
        .dispatch_state = Scena00DispatchState,
    };
}

} // namespace bof3::story

// --- SCENA01: Cedar Woods & Bunyan ---
namespace bof3::story {
namespace {

// Retail Act 1 Cedar Woods / Bunyan / McNeil area IDs (SCENA01).
constexpr u32 kAreaCedarWoodsHouse = 27u;
constexpr u32 kAreaCedarWoodsTrail = 28u;
constexpr u32 kAreaBunyanHut = 29u;
constexpr u32 kAreaMcNeilVillage = 0u;
constexpr u32 kAreaMcNeilFarm = 1u;
constexpr u32 kAreaMcNeilManorRoof = 5u;

constexpr u16 kCabinRestTriggerX = 5u;
constexpr u16 kCabinRestTriggerY = 5u;
constexpr u16 kAmbushTriggerX = 18u;
constexpr u16 kAmbushTriggerY = 14u;
constexpr u16 kBunyanPlateTriggerX = 12u;
constexpr u16 kBunyanPlateTriggerY = 8u;
constexpr u16 kMcNeilRoofTriggerX = 20u;
constexpr u16 kMcNeilRoofTriggerY = 16u;
constexpr u16 kCedarFireCellX = 0x49u;
constexpr u16 kCedarFireCellY = 0x0Cu;
constexpr u16 kCedarFirePaletteId = 0x0Cu;

constexpr u32 kFlagCedarHouseWoken = 0x0101u;
constexpr u32 kFlagCedarAmbushCleared = 0x0102u;
constexpr u32 kFlagBunyanPlateReceived = 0x0103u;
constexpr u32 kFlagNueDefeated = 0x0104u;
constexpr u32 kFlagMcNeilRoofEscaped = 0x0105u;

constexpr u32 kBgmCedarWoods = 7u;
constexpr u32 kBgmMcNeilNight = 9u;
constexpr u32 kXaRestJingle = 1u;
constexpr u32 kEncounterNue = 3u;
constexpr u32 kEncounterBalioSunder = 4u;
constexpr u32 kPartyPresetRyuReiTeepo = 1u;
constexpr u8 kRestConfirmVar = 0x64u;
constexpr u8 kRestDeclineVar = 0x65u;

constexpr u8 kStepCabinRest = 1u;
constexpr u8 kStepCedarAmbush = 2u;
constexpr u8 kStepBunyanNue = 3u;
constexpr u8 kStepMcNeilRooftop = 4u;

constexpr u8 kRestSubFadeWait = 0x14u;
constexpr u8 kRestSubXaWait = 0x16u;
constexpr u8 kRestSubDone = 0x18u;
constexpr u8 kRestWakeScriptVar = 8u;
constexpr u32 kMcNeilEscapeSpawnX = 12u;
constexpr u32 kMcNeilEscapeSpawnY = 12u;
constexpr i32 kProbeTriggerRoof = 3;

void Scena01Init(ScenarioHost& host) {
    host.state.scenario_id = static_cast<u8>(kScenarioIdCedarWoods);
    host.state.step = 0u;
    host.state.sub_step = 0u;
    host.state.timer = 0u;
    host.state.script_vars.fill(0u);
    host.state.script_active = false;
    host.SetFlag(kFlagCedarHouseWoken, true);
    host.Emit(ScenarioAction{.kind = ScenarioAction::Kind::SetupParty, .param_a = kPartyPresetRyuReiTeepo});
    host.Emit(ScenarioAction{.kind = ScenarioAction::Kind::PlayBgm, .param_a = kBgmCedarWoods});
}

void RunCabinRestStep(ScenarioHost& host) {
    auto& st = host.state;
    switch (st.sub_step) {
    case 0u:
        if (st.script_vars[0] == kRestConfirmVar) {
            st.script_vars[0] = 0u;
            host.Emit(ScenarioAction{.kind = ScenarioAction::Kind::FadeOut});
            st.sub_step = kRestSubFadeWait;
        } else if (st.script_vars[0] == kRestDeclineVar) {
            st.script_vars[0] = 0u;
            st.script_vars[1] = 0u;
            st.script_vars[2] = 0u;
            st.script_active = false;
            st.step = 0u;
            st.sub_step = 0u;
        }
        break;
    case kRestSubFadeWait:
        if (st.fade_busy) {
            return;
        }
        host.Emit(ScenarioAction{.kind = ScenarioAction::Kind::StartXa, .param_a = kXaRestJingle});
        st.sub_step = kRestSubXaWait;
        break;
    case kRestSubXaWait:
        if (!st.xa_idle) {
            return;
        }
        st.script_vars[2] = kRestWakeScriptVar;
        host.Emit(ScenarioAction{
            .kind = ScenarioAction::Kind::WarpArea,
            .area_id = kAreaCedarWoodsHouse,
            .param_a = kCabinRestTriggerX,
            .param_b = kCabinRestTriggerY,
        });
        host.Emit(ScenarioAction{.kind = ScenarioAction::Kind::PlayBgm, .param_a = kBgmCedarWoods});
        st.sub_step = kRestSubDone;
        break;
    case kRestSubDone:
        st.script_vars[1] = 0u;
        st.script_vars[2] = 0u;
        st.script_active = false;
        st.step = 0u;
        st.sub_step = 0u;
        break;
    default:
        break;
    }
}

void Scena01DispatchState(ScenarioHost& host, u8 step) {
    auto& st = host.state;
    switch (step) {
    case kStepCabinRest:
        RunCabinRestStep(host);
        break;
    case kStepCedarAmbush:
        if (st.sub_step == 0u) {
            host.Emit(ScenarioAction{
                .kind = ScenarioAction::Kind::RequestMessage, .area_id = kAreaCedarWoodsTrail, .param_a = 2u});
            st.sub_step = 1u;
        } else if (!st.message_busy) {
            host.SetFlag(kFlagCedarAmbushCleared, true);
            st.script_active = false;
            st.step = 0u;
            st.sub_step = 0u;
        }
        break;
    case kStepBunyanNue:
        if (st.sub_step == 0u) {
            host.SetFlag(kFlagBunyanPlateReceived, true);
            host.Emit(ScenarioAction{
                .kind = ScenarioAction::Kind::StartBattle,
                .area_id = kAreaBunyanHut,
                .param_a = kEncounterNue,
            });
            st.sub_step = 1u;
        } else if (!st.battle_busy) {
            host.SetFlag(kFlagNueDefeated, true);
            st.script_active = false;
            st.step = 0u;
            st.sub_step = 0u;
        }
        break;
    case kStepMcNeilRooftop:
        if (st.sub_step == 0u) {
            host.Emit(ScenarioAction{.kind = ScenarioAction::Kind::PlayBgm, .param_a = kBgmMcNeilNight});
            if (host.prim_emitter != nullptr) {
                host.prim_emitter->CellSetPalette(kCedarFireCellX, kCedarFireCellY, kCedarFirePaletteId);
            }
            host.Emit(ScenarioAction{
                .kind = ScenarioAction::Kind::SetCellPalette,
                .param_a = kCedarFireCellX,
                .param_b = kCedarFireCellY,
                .param_c = kCedarFirePaletteId,
            });
            host.Emit(ScenarioAction{
                .kind = ScenarioAction::Kind::StartBattle,
                .area_id = kAreaMcNeilManorRoof,
                .param_a = kEncounterBalioSunder,
            });
            st.sub_step = 1u;
        } else if (!st.battle_busy) {
            host.SetFlag(kFlagMcNeilRoofEscaped, true);
            host.Emit(ScenarioAction{
                .kind = ScenarioAction::Kind::WarpArea,
                .area_id = kAreaMcNeilVillage,
                .param_a = kMcNeilEscapeSpawnX,
                .param_b = kMcNeilEscapeSpawnY,
            });
            st.script_active = false;
            st.step = 0u;
            st.sub_step = 0u;
        }
        break;
    default:
        break;
    }
}

void Scena01Frame(ScenarioHost& host) {
    ++host.state.frame_count;
    if (host.state.step != 0u) {
        Scena01DispatchState(host, host.state.step);
    }
}

struct YrallWoodsProbeTrigger {
    u32 area_id;
    u32 alt_area_id;
    u32 cleared_flag;
    u16 x;
    u16 y;
    u8 step;
    i32 result;
};

constexpr std::array<YrallWoodsProbeTrigger, 4> kYrallWoodsTriggers{{
    {kAreaCedarWoodsHouse, kAreaCedarWoodsHouse, 0u, kCabinRestTriggerX, kCabinRestTriggerY, kStepCabinRest, 0},
    {kAreaCedarWoodsTrail, kAreaCedarWoodsTrail, kFlagCedarAmbushCleared, kAmbushTriggerX, kAmbushTriggerY,
     kStepCedarAmbush, 1},
    {kAreaBunyanHut, kAreaBunyanHut, kFlagNueDefeated, kBunyanPlateTriggerX, kBunyanPlateTriggerY, kStepBunyanNue, 2},
    {kAreaMcNeilManorRoof, kAreaMcNeilFarm, kFlagMcNeilRoofEscaped, kMcNeilRoofTriggerX, kMcNeilRoofTriggerY,
     kStepMcNeilRooftop, kProbeTriggerRoof},
}};

i32 Scena01ProbePosition(ScenarioHost& host, u16 x, u16 y) {
    for (const auto& trig : kYrallWoodsTriggers) {
        const bool area_match = (host.state.area_id == trig.area_id || host.state.area_id == trig.alt_area_id);
        if (!area_match || x != trig.x || y != trig.y) {
            continue;
        }
        if (trig.cleared_flag != 0u && host.TestFlag(trig.cleared_flag)) {
            continue;
        }
        host.state.step = trig.step;
        host.state.sub_step = 0u;
        host.state.script_active = true;
        return trig.result;
    }
    return -1;
}

} // namespace

ScenarioProgram MakeScena01Program() noexcept {
    return ScenarioProgram{
        .scenario_id = kScenarioIdCedarWoods,
        .name = "scena01",
        .on_init = Scena01Init,
        .on_frame = Scena01Frame,
        .probe_position = Scena01ProbePosition,
        .dispatch_state = Scena01DispatchState,
    };
}

void RegisterAct1ScenarioPrograms(ProgramRegistry<ScenarioProgram>& registry) {
    const auto s0 = MakeScena00Program();
    registry.Register(s0.scenario_id, s0.name, s0);
    const auto s1 = MakeScena01Program();
    registry.Register(s1.scenario_id, s1.name, s1);
}

} // namespace bof3::story
