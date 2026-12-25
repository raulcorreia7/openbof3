// [bof3:angel_tower] Source: SCENA05..SCENA07 (emi/scenario/scena05..07/00 :: Scene_CheckContestStep,
// Scene_CheckRhapalaStep, Scene_CheckAngelStep)
#include "scena_childhood_internal.hpp"

namespace bof3::story {
namespace {

// Retail Childhood Late area IDs (SCENA05..07).
constexpr u32 kAreaDaunaMineGarr = 32u;
constexpr u32 kAreaRhapalaEntrance = 57u;
constexpr u32 kAreaMaekyssGorge = 67u;
constexpr u32 kAreaUrkanTapa = 74u;
constexpr u32 kAreaLighthouseInside = 77u;
constexpr u32 kAreaContestOuter = 78u;
constexpr u32 kAreaContestFirstFight = 79u;
constexpr u32 kAreaContestGarrFight = 80u;
constexpr u32 kAreaContestEmitaiFight = 81u;
constexpr u32 kAreaAngelTowerLower = 84u;
constexpr u32 kAreaAngelTowerGarrFight = 85u;
constexpr u32 kAreaBeydTraining = 92u;
constexpr u32 kAreaMountZubloGisshan = 103u;
constexpr u32 kAreaTidalCavesInner = 106u;
constexpr u32 kAreaTidalCavesInnerTidal = 107u;

constexpr u32 kEncounterContestPrelim = 18u;
constexpr u32 kEncounterContestEmitai = 21u;
constexpr u32 kEncounterContestGarr = 22u;
constexpr u32 kEncounterStallion = 24u;
constexpr u32 kEncounterBeydZigDuel = 27u;
constexpr u32 kEncounterGazer = 28u;
constexpr u32 kEncounterDolphin = 29u;
constexpr u32 kEncounterGisshan = 30u;
constexpr u32 kEncounterGarrAngelTower = 31u;

constexpr u32 kBgmContest = 18u;
constexpr u32 kBgmRhapala = 22u;
constexpr u32 kBgmAngelTower = 25u;
constexpr u32 kXaTimeskip = 2u;

constexpr u32 kPartyPresetWithGarr = 5u;

constexpr u16 kFxBeaconPaletteId = 0x1Cu;
constexpr u16 kFxSealPaletteId = 0x20u;

constexpr internal::ChildhoodScenarioTable kScena05Table{
    .scenario_id = kScenarioIdContest,
    .bgm_id = kBgmContest,
    .beats = {{
        {
            .step = 1u,
            .trigger_area = kAreaContestOuter,
            .alt_trigger_area = kAreaContestFirstFight,
            .trigger_x = 72u,
            .trigger_y = 7u,
            .completion_flag = kFlagScena05PrelimsCleared,
            .message_id = 30u,
            .battle_id = kEncounterContestPrelim,
            .warp_area = kAreaContestFirstFight,
            .warp_x = 72u,
            .warp_y = 7u,
        },
        {
            .step = 2u,
            .trigger_area = kAreaContestEmitaiFight,
            .alt_trigger_area = kAreaContestEmitaiFight,
            .trigger_x = 53u,
            .trigger_y = 7u,
            .completion_flag = kFlagScena05EmitaiDefeated,
            .message_id = 32u,
            .battle_id = kEncounterContestEmitai,
        },
        {
            .step = 3u,
            .trigger_area = kAreaContestGarrFight,
            .alt_trigger_area = kAreaContestGarrFight,
            .trigger_x = 40u,
            .trigger_y = 20u,
            .completion_flag = kFlagScena05GarrJoined,
            .message_id = 34u,
            .battle_id = kEncounterContestGarr,
            .warp_area = kAreaMaekyssGorge,
            .warp_x = 29u,
            .warp_y = 52u,
            .party_preset = kPartyPresetWithGarr,
        },
        {
            .step = 4u,
            .trigger_area = kAreaMaekyssGorge,
            .alt_trigger_area = kAreaMaekyssGorge,
            .trigger_x = 29u,
            .trigger_y = 52u,
            .completion_flag = kFlagScena05StallionDefeated,
            .battle_id = kEncounterStallion,
            .warp_area = kAreaRhapalaEntrance,
            .warp_x = 44u,
            .warp_y = 82u,
            .advance_scenario = kScenarioIdRhapala,
            .shake_camera = true,
        },
    }},
};

constexpr internal::ChildhoodScenarioTable kScena06Table{
    .scenario_id = kScenarioIdRhapala,
    .bgm_id = kBgmRhapala,
    .beats = {{
        {
            .step = 1u,
            .trigger_area = kAreaBeydTraining,
            .alt_trigger_area = kAreaRhapalaEntrance,
            .trigger_x = 14u,
            .trigger_y = 60u,
            .completion_flag = kFlagScena06BeydCleared,
            .message_id = 8u,
            .battle_id = kEncounterBeydZigDuel,
        },
        {
            .step = 2u,
            .trigger_area = kAreaLighthouseInside,
            .alt_trigger_area = kAreaLighthouseInside,
            .trigger_x = 22u,
            .trigger_y = 18u,
            .completion_flag = kFlagScena06BeaconLit,
            .message_id = 26u,
            .palette_id = kFxBeaconPaletteId,
        },
        {
            .step = 3u,
            .trigger_area = kAreaLighthouseInside,
            .alt_trigger_area = kAreaLighthouseInside,
            .trigger_x = 22u,
            .trigger_y = 10u,
            .completion_flag = kFlagScena06GazerDefeated,
            .message_id = 27u,
            .battle_id = kEncounterGazer,
        },
        {
            .step = 4u,
            .trigger_area = kAreaMountZubloGisshan,
            .alt_trigger_area = kAreaMountZubloGisshan,
            .trigger_x = 16u,
            .trigger_y = 32u,
            .completion_flag = kFlagScena06ZubloCleared,
            .battle_id = kEncounterGisshan,
            .warp_area = kAreaUrkanTapa,
            .warp_x = 52u,
            .warp_y = 20u,
            .advance_scenario = kScenarioIdAngelTower,
            .shake_camera = true,
        },
    }},
};

constexpr internal::ChildhoodScenarioTable kScena07Table{
    .scenario_id = kScenarioIdAngelTower,
    .bgm_id = kBgmAngelTower,
    .beats = {{
        {
            .step = 1u,
            .trigger_area = kAreaUrkanTapa,
            .alt_trigger_area = kAreaUrkanTapa,
            .trigger_x = 52u,
            .trigger_y = 20u,
            .completion_flag = kFlagScena07UrkanCleared,
            .message_id = 16u,
        },
        {
            .step = 2u,
            .trigger_area = kAreaTidalCavesInner,
            .alt_trigger_area = kAreaTidalCavesInnerTidal,
            .trigger_x = 24u,
            .trigger_y = 18u,
            .completion_flag = kFlagScena07DolphinDefeated,
            .battle_id = kEncounterDolphin,
            .warp_area = kAreaTidalCavesInnerTidal,
            .warp_x = 24u,
            .warp_y = 30u,
        },
        {
            .step = 3u,
            .trigger_area = kAreaAngelTowerLower,
            .alt_trigger_area = kAreaAngelTowerLower,
            .trigger_x = 30u,
            .trigger_y = 24u,
            .completion_flag = kFlagScena07TowerDoorOpened,
            .message_id = 16u,
            .warp_area = kAreaAngelTowerGarrFight,
            .warp_x = 37u,
            .warp_y = 28u,
            .palette_id = kFxSealPaletteId,
        },
        {
            .step = 4u,
            .trigger_area = kAreaAngelTowerGarrFight,
            .alt_trigger_area = kAreaAngelTowerGarrFight,
            .trigger_x = 37u,
            .trigger_y = 28u,
            .completion_flag = kFlagScena07ChildhoodComplete,
            .battle_id = kEncounterGarrAngelTower,
            .warp_area = kAreaDaunaMineGarr,
            .warp_x = 144u,
            .warp_y = 85u,
            .party_preset = internal::kPartyPresetRyuSolo,
            .xa_id = kXaTimeskip,
            .advance_scenario = kScenarioIdAdultMine,
            .shake_camera = true,
            .fade_out = true,
        },
    }},
};

void Scena05Init(ScenarioHost& host) {
    internal::InitChildhoodTable(host, kScena05Table);
}
void Scena05Frame(ScenarioHost& host) {
    internal::FrameChildhoodTable(host, kScena05Table);
}
i32 Scena05Probe(ScenarioHost& host, u16 x, u16 y) {
    return internal::ProbeChildhoodTable(host, kScena05Table, x, y);
}
void Scena05Dispatch(ScenarioHost& host, u8 step) {
    internal::DispatchChildhoodTable(host, kScena05Table, step);
}

void Scena06Init(ScenarioHost& host) {
    internal::InitChildhoodTable(host, kScena06Table);
}
void Scena06Frame(ScenarioHost& host) {
    internal::FrameChildhoodTable(host, kScena06Table);
}
i32 Scena06Probe(ScenarioHost& host, u16 x, u16 y) {
    return internal::ProbeChildhoodTable(host, kScena06Table, x, y);
}
void Scena06Dispatch(ScenarioHost& host, u8 step) {
    internal::DispatchChildhoodTable(host, kScena06Table, step);
}

void Scena07Init(ScenarioHost& host) {
    internal::InitChildhoodTable(host, kScena07Table);
}
void Scena07Frame(ScenarioHost& host) {
    internal::FrameChildhoodTable(host, kScena07Table);
}
i32 Scena07Probe(ScenarioHost& host, u16 x, u16 y) {
    return internal::ProbeChildhoodTable(host, kScena07Table, x, y);
}
void Scena07Dispatch(ScenarioHost& host, u8 step) {
    internal::DispatchChildhoodTable(host, kScena07Table, step);
}

} // namespace

ScenarioProgram MakeScena05Program() noexcept {
    return ScenarioProgram{
        .scenario_id = kScenarioIdContest,
        .name = "scena05",
        .on_init = Scena05Init,
        .on_frame = Scena05Frame,
        .probe_position = Scena05Probe,
        .dispatch_state = Scena05Dispatch,
    };
}

ScenarioProgram MakeScena06Program() noexcept {
    return ScenarioProgram{
        .scenario_id = kScenarioIdRhapala,
        .name = "scena06",
        .on_init = Scena06Init,
        .on_frame = Scena06Frame,
        .probe_position = Scena06Probe,
        .dispatch_state = Scena06Dispatch,
    };
}

ScenarioProgram MakeScena07Program() noexcept {
    return ScenarioProgram{
        .scenario_id = kScenarioIdAngelTower,
        .name = "scena07",
        .on_init = Scena07Init,
        .on_frame = Scena07Frame,
        .probe_position = Scena07Probe,
        .dispatch_state = Scena07Dispatch,
    };
}

void RegisterChildhoodScenarios(ProgramRegistry<ScenarioProgram>& registry) {
    const std::array<ScenarioProgram, kChildhoodScenarioCount> programs{{
        MakeScena02Program(),
        MakeScena03Program(),
        MakeScena04Program(),
        MakeScena05Program(),
        MakeScena06Program(),
        MakeScena07Program(),
    }};
    for (const auto& prog : programs) {
        registry.Register(prog.scenario_id, prog.name, prog);
    }
}

} // namespace bof3::story
