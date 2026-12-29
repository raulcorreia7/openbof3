// [bof3:dauna_mine] Act 1 prologue chapters: Dauna Mine (SCENA00) and Cedar Woods (SCENA01).
// Source: bof3-decomp src/overlays/scenario/scena00/00/, src/overlays/scenario/scena01/00/
#include <bof3/story/scenarios/scenario.hpp>
#include <bof3/systems/core/dispatch_table.hpp>

#include <array>

namespace bof3::story {
namespace {

// --- Dauna Mine (SCENA00) ---
enum class DaunaStep : u8 {
    MineIntro = 1u,
    WhelpAwaken = 2u,
    WorkerEscape = 3u,
    TrainCageEscape = 4u,
};

enum class CagePhase : u8 {
    Intro = 0u,
    Wait = 3u,
    Prompt = 4u,
    Rocking = 5u,
    Derail = 6u,
};

struct CageEscapeConfig {
    u16 wait_ticks = 60u;
    u16 timeout_ticks = 900u;
    u8 rock_inputs_required = 31u;
    u8 rock_decay_ticks = 21u;
    u32 directional_mask = 0x0Fu;
    u8 var_fade_in = 0x10u;
    u8 var_ready = 0x11u;
    u8 var_rocking = 0x12u;
    u8 var_derailed = 0x13u;
    Cell cedar_wake_spawn{10u, 10u};
};
constexpr CageEscapeConfig kCageEscape{};

constexpr Cell kWhelpCrystalCell{99u, 20u};
constexpr Cell kWhelpExitCell{52u, 67u};
constexpr Cell kTrainDerailCell{16u, 48u};
constexpr u16 kFloorCharPaletteId = 20u;
// Retail decomp audio cues from scena00/{dauna_mine_whelp,scenario_triggers,scene_frame}.c
constexpr u32 kDaunaWhelpBgm = 3u;
constexpr u32 kDaunaWorkerSfx = 4u;
constexpr u32 kDaunaMineEscapeBgm = 6u;
constexpr u32 kDaunaDerailSfx = 14u;

void InitDaunaMine(ScenarioHost& host) {
    InitChapter(host, Chapter::DaunaMine, Bgm::MineTheme);
    host.EnterStep(DaunaStep::MineIntro);
}

void StepCageRocking(ScenarioHost& host) {
    auto& st = host.state;
    if ((st.pressed_mask & kCageEscape.directional_mask) != 0u) {
        st.script_vars[0] = 0u;
        ++st.script_vars[1];
        host.ShakeCamera();
    } else if (++st.script_vars[0] >= kCageEscape.rock_decay_ticks) {
        st.script_vars[0] = 0u;
        st.script_vars[1] = 0u;
    }
    if (st.timer > 0u) --st.timer;
    if (st.script_vars[1] >= kCageEscape.rock_inputs_required || st.timer == 0u) {
        st.script_vars[2] = kCageEscape.var_derailed;
        st.sub_step = Id(CagePhase::Derail);
        st.timer = 0u;
    }
}

void StepCageDerail(ScenarioHost& host) {
    host.PlaySfx(kDaunaDerailSfx)
        .Flag(StoryFlag::TrainDerailed)
        .FadeOut()
        .WarpTo(Area::CedarWoodsWake, kCageEscape.cedar_wake_spawn)
        .AdvanceTo(Chapter::CedarWoods)
        .FinishStep();
}

void RunDaunaMineIntro(ScenarioHost& host) {
    auto& st = host.state;
    if (st.sub_step == 0u) {
        host.WarpTo(Area::DaunaMineWhelp, kWhelpCrystalCell).ShowMessage(Area::DaunaMineWhelp, 1u);
        st.sub_step = 1u;
    } else if (!st.message_busy) {
        host.EnterStep(DaunaStep::WhelpAwaken);
    }
}

void RunDaunaWhelpAwaken(ScenarioHost& host) {
    auto& st = host.state;
    if (st.sub_step == 0u) {
        host.Flag(StoryFlag::WhelpAwakened).PlayBgm(kDaunaWhelpBgm);
        if (host.prim_emitter != nullptr) {
            host.prim_emitter->CellSetPalette(static_cast<u16>(kWhelpCrystalCell.x + 1u), kWhelpCrystalCell.y,
                                              kFloorCharPaletteId);
        }
        host.PaintCell(Area::None, kWhelpCrystalCell, kFloorCharPaletteId)
            .StartBattle(Area::DaunaMineWhelp, Encounter::GaryMogu);
        st.sub_step = 1u;
    } else if (!st.battle_busy) {
        host.Flag(StoryFlag::GaryMoguDefeated).SetParty(PartyPreset::WhelpSolo).FinishStep();
    }
}

void RunDaunaWorkerEscape(ScenarioHost& host) {
    auto& st = host.state;
    if (st.sub_step == 0u) {
        host.PlaySfx(kDaunaWorkerSfx)
            .PlayBgm(kDaunaMineEscapeBgm)
            .StartBattle(Area::DaunaMineWorker, Encounter::Miners);
        st.sub_step = 1u;
    } else if (!st.battle_busy) {
        host.Flag(StoryFlag::MineEscaped)
            .WarpTo(Area::DaunaMineTrain, kTrainDerailCell)
            .EnterStep(DaunaStep::TrainCageEscape);
    }
}

void RunTrainCageEscape(ScenarioHost& host) {
    auto& st = host.state;
    switch (static_cast<CagePhase>(st.sub_step)) {
    case CagePhase::Intro:
        if (st.timer > 0u) {
            --st.timer;
            return;
        }
        st.script_vars[2] = kCageEscape.var_fade_in;
        host.FadeIn().PlaySfx(Sfx::CageRattle);
        st.timer = kCageEscape.wait_ticks;
        st.sub_step = Id(CagePhase::Wait);
        break;
    case CagePhase::Wait:
        if (st.timer > 0u) {
            --st.timer;
            return;
        }
        st.script_vars[2] = kCageEscape.var_ready;
        st.timer = kCageEscape.timeout_ticks;
        st.sub_step = Id(CagePhase::Prompt);
        break;
    case CagePhase::Prompt:
        if (st.timer > 0u) --st.timer;
        if ((st.pressed_mask & kCageEscape.directional_mask) != 0u || st.timer == 0u) {
            st.script_vars[0] = 0u;
            st.script_vars[1] = 0u;
            st.script_vars[2] = kCageEscape.var_rocking;
            host.ShakeCamera();
            st.timer = kCageEscape.timeout_ticks;
            st.sub_step = Id(CagePhase::Rocking);
        }
        break;
    case CagePhase::Rocking:
        StepCageRocking(host);
        break;
    case CagePhase::Derail:
        StepCageDerail(host);
        break;
    }
}

using ScenarioStepFn = void (*)(ScenarioHost&);
constexpr std::array<ScenarioStepFn, 5u> kDaunaStepHandlers{{
    nullptr,
    RunDaunaMineIntro,
    RunDaunaWhelpAwaken,
    RunDaunaWorkerEscape,
    RunTrainCageEscape,
}};

void DispatchDaunaMine(ScenarioHost& host, u8 step) {
    (void)DispatchByteFrom(kDaunaStepHandlers, 0u, step, host);
}

void TickDaunaMine(ScenarioHost& host) {
    ++host.state.frame_count;
    if (host.state.step != 0u) {
        DispatchDaunaMine(host, host.state.step);
    }
}

constexpr std::array<ScenarioTrigger, 4> kDaunaMineTriggers{{
    {.area = Area::DaunaMineEntrance, .cell = kWhelpCrystalCell, .step = Id(DaunaStep::MineIntro), .result = 0},
    {.area = Area::DaunaMineWhelp,
     .cell = kWhelpCrystalCell,
     .unless_flag = StoryFlag::GaryMoguDefeated,
     .step = Id(DaunaStep::WhelpAwaken),
     .result = 1},
    {.area = Area::DaunaMineWorker,
     .cell = kWhelpExitCell,
     .unless_flag = StoryFlag::MineEscaped,
     .step = Id(DaunaStep::WorkerEscape),
     .result = 2},
    {.area = Area::DaunaMineTrain,
     .cell = kTrainDerailCell,
     .unless_flag = StoryFlag::TrainDerailed,
     .step = Id(DaunaStep::TrainCageEscape),
     .result = 3},
}};

i32 ProbeDaunaMine(ScenarioHost& host, u16 x, u16 y) {
    return host.ProbeTriggers({x, y}, kDaunaMineTriggers);
}

// --- Cedar Woods & Bunyan (SCENA01) ---
enum class CedarStep : u8 {
    CabinRest = 1u,
    CedarAmbush = 2u,
    BunyanNue = 3u,
    McNeilRooftop = 4u,
};

enum class CabinRestPhase : u8 {
    Prompt = 0u,
    FadeWait = 0x14u,
    XaWait = 0x16u,
    Done = 0x18u,
};

struct CedarWoodsConfig {
    Cell cabin_rest{5u, 5u};
    Cell ambush{18u, 14u};
    Cell bunyan_plate{12u, 8u};
    Cell mcneil_roof{20u, 16u};
    Cell fire_fx{0x49u, 0x0Cu};
    Cell mcneil_escape_spawn{12u, 12u};
    u16 fire_palette_id = 0x0Cu;
    u32 xa_rest_jingle = 1u;
    u8 rest_confirm_var = 0x64u;
    u8 rest_decline_var = 0x65u;
    u8 rest_wake_var = 8u;
};
constexpr CedarWoodsConfig kCedarWoods{};

void InitCedarWoods(ScenarioHost& host) {
    InitChapter(host, Chapter::CedarWoods, Bgm::CedarWoods, PartyPreset::YoungRyuTeepoRei);
    host.Flag(StoryFlag::CedarHouseWoken);
}

void RunCabinRest(ScenarioHost& host) {
    auto& st = host.state;
    switch (static_cast<CabinRestPhase>(st.sub_step)) {
    case CabinRestPhase::Prompt:
        if (st.script_vars[0] == kCedarWoods.rest_confirm_var) {
            st.script_vars[0] = 0u;
            host.FadeOut();
            st.sub_step = Id(CabinRestPhase::FadeWait);
        } else if (st.script_vars[0] == kCedarWoods.rest_decline_var) {
            st.script_vars.fill(0u);
            host.FinishStep();
        }
        break;
    case CabinRestPhase::FadeWait:
        if (st.fade_busy) return;
        host.PlayVoice(kCedarWoods.xa_rest_jingle);
        st.sub_step = Id(CabinRestPhase::XaWait);
        break;
    case CabinRestPhase::XaWait:
        if (!st.xa_idle) return;
        st.script_vars[2] = kCedarWoods.rest_wake_var;
        host.WarpTo(Area::CedarWoodsHouse, kCedarWoods.cabin_rest).PlayBgm(Bgm::CedarWoods);
        st.sub_step = Id(CabinRestPhase::Done);
        break;
    case CabinRestPhase::Done:
        st.script_vars[1] = 0u;
        st.script_vars[2] = 0u;
        host.FinishStep();
        break;
    }
}

// Retail decomp cues from scena01/{bunyan_before_nue,bunyan_plate,cedar_woods_house,farm}.c
constexpr u32 kCedarAmbushBgm = 26u;
constexpr u32 kBunyanPlateSfx = 3u;
constexpr u32 kBunyanBeforeNueBgm = 10u;
constexpr u32 kNueAlertSfx = 15u;

void RunCedarAmbush(ScenarioHost& host) {
    if (host.state.sub_step == 0u) {
        host.PlayBgm(kCedarAmbushBgm);
    }
    host.RunMessageStep(Area::CedarWoodsTrail, 2u, StoryFlag::CedarAmbushCleared);
}

void RunBunyanNue(ScenarioHost& host) {
    if (host.state.sub_step == 0u) {
        host.Flag(StoryFlag::BunyanPlateReceived)
            .PlaySfx(kBunyanPlateSfx)
            .PlayBgm(kBunyanBeforeNueBgm)
            .PlaySfx(kNueAlertSfx);
    }
    host.RunBattleStep(Area::BunyanHut, Encounter::Nue, StoryFlag::NueDefeated);
}

void RunMcNeilRooftop(ScenarioHost& host) {
    auto& st = host.state;
    if (st.sub_step == 0u) {
        host.PlayBgm(Bgm::McNeilNight)
            .PaintCell(Area::None, kCedarWoods.fire_fx, kCedarWoods.fire_palette_id)
            .StartBattle(Area::McNeilManorRoofAct1, Encounter::BalioSunder);
        st.sub_step = 1u;
    } else if (!st.battle_busy) {
        host.Flag(StoryFlag::McNeilRoofEscaped)
            .WarpTo(Area::McNeilVillage, kCedarWoods.mcneil_escape_spawn)
            .FinishStep();
    }
}

constexpr std::array<ScenarioStepFn, 5u> kCedarStepHandlers{{
    nullptr,
    RunCabinRest,
    RunCedarAmbush,
    RunBunyanNue,
    RunMcNeilRooftop,
}};

void DispatchCedarWoods(ScenarioHost& host, u8 step) {
    (void)DispatchByteFrom(kCedarStepHandlers, 0u, step, host);
}

void TickCedarWoods(ScenarioHost& host) {
    ++host.state.frame_count;
    if (host.state.step != 0u) {
        DispatchCedarWoods(host, host.state.step);
    }
}

constexpr std::array<ScenarioTrigger, 4> kCedarWoodsTriggers{{
    {.area = Area::CedarWoodsHouse, .cell = kCedarWoods.cabin_rest, .step = Id(CedarStep::CabinRest), .result = 0},
    {.area = Area::CedarWoodsTrail,
     .cell = kCedarWoods.ambush,
     .unless_flag = StoryFlag::CedarAmbushCleared,
     .step = Id(CedarStep::CedarAmbush),
     .result = 1},
    {.area = Area::BunyanHut,
     .cell = kCedarWoods.bunyan_plate,
     .unless_flag = StoryFlag::NueDefeated,
     .step = Id(CedarStep::BunyanNue),
     .result = 2},
    {.area = Area::McNeilManorRoofAct1,
     .alt_area = Area::McNeilFarm,
     .cell = kCedarWoods.mcneil_roof,
     .unless_flag = StoryFlag::McNeilRoofEscaped,
     .step = Id(CedarStep::McNeilRooftop),
     .result = 3},
}};

i32 ProbeCedarWoods(ScenarioHost& host, u16 x, u16 y) {
    return host.ProbeTriggers({x, y}, kCedarWoodsTriggers);
}

} // namespace

ScenarioProgram MakeDaunaMineChapter() {
    return ScenarioProgram{
        .scenario_id = Id(Chapter::DaunaMine),
        .name = "scena00",
        .on_init = InitDaunaMine,
        .on_frame = TickDaunaMine,
        .probe_position = ProbeDaunaMine,
        .dispatch_state = DispatchDaunaMine,
    };
}

ScenarioProgram MakeCedarWoodsChapter() {
    return ScenarioProgram{
        .scenario_id = Id(Chapter::CedarWoods),
        .name = "scena01",
        .on_init = InitCedarWoods,
        .on_frame = TickCedarWoods,
        .probe_position = ProbeCedarWoods,
        .dispatch_state = DispatchCedarWoods,
    };
}

void RegisterAct1ScenarioPrograms(ProgramRegistry<ScenarioProgram>& registry) {
    const auto dauna = MakeDaunaMineChapter();
    registry.Register(dauna.scenario_id, dauna.name, dauna);
    const auto cedar = MakeCedarWoodsChapter();
    registry.Register(cedar.scenario_id, cedar.name, cedar);
}

} // namespace bof3::story
