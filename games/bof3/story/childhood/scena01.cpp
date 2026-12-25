// [bof3:yrall_woods] Source: SCENA01 (emi/scenario/scena01/00 :: Scene_StartPositionEvent, Scene_CheckWoodsCell,
// Scene_BunyanPlateBegin)
#include <bof3/story/data/scenario_program.hpp>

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
