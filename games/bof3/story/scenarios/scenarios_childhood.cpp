// [bof3:mcneil_manor] Clean-room early childhood scenario logic (SCENA02..SCENA04).
#include <bof3/story/scenarios/scenario.hpp>

namespace bof3::story {
namespace {

// Retail Childhood Early area IDs (SCENA02..04).
constexpr u32 kAreaMcNeilVillage = 0u;
constexpr u32 kAreaCedarWoodsBunyan = 8u;
constexpr u32 kAreaCedarWoodsBalioSunder = 11u;
constexpr u32 kAreaMcNeilManorArea = 15u;
constexpr u32 kAreaMcNeilManorCourtyard = 26u;
constexpr u32 kAreaMcNeilManor = 27u;
constexpr u32 kAreaMcNeilManorRoof = 28u;
constexpr u32 kAreaWyndiaLower = 37u;
constexpr u32 kAreaWyndiaCastle = 39u;
constexpr u32 kAreaMomoTowerFirstFloor = 40u;
constexpr u32 kAreaWyndiaCastleBasement = 41u;
constexpr u32 kAreaMomoTowerOutside = 42u;
constexpr u32 kAreaWyndiaWorldMap = 45u;
constexpr u32 kAreaMomoTowerTop = 48u;
constexpr u32 kAreaPlant = 49u;
constexpr u32 kAreaDump = 52u;
constexpr u32 kAreaRocketLanding = 54u;
constexpr u32 kAreaWyndianCatacombs = 56u;
constexpr u32 kAreaMountBoumoreSecond = 71u;
constexpr u32 kAreaContestOuter = 78u;
constexpr u32 kAreaMountBoumoreFirst = 99u;
constexpr u32 kAreaWyndiaBasementTeleporter = 100u;

constexpr u32 kEncounterAmalgam = 12u;
constexpr u32 kEncounterBalioSunderCapture = 13u;
constexpr u32 kEncounterBalioSunderRescue = 16u;
constexpr u32 kEncounterMutant = 17u;

constexpr u32 kBgmMcNeilManor = 10u;
constexpr u32 kBgmWyndia = 12u;
constexpr u32 kBgmMomoTower = 15u;
constexpr u32 kSeRocketLaunch = 14u;

constexpr u32 kPartyPresetRyuSolo = 1u;
constexpr u32 kPartyPresetRyuNina = 2u;
constexpr u32 kPartyPresetRyuNinaMomo = 3u;
constexpr u32 kPartyPresetWithPeco = 4u;

constexpr u16 kFxFirePaletteId = 0x0Cu;
constexpr u16 kFxPedestalPaletteId = 0x14u;
constexpr u16 kFxTrapPaletteId = 0x18u;

constexpr std::array<ScenarioBeatSpec, 4u> kScena02TableBeats{{
    {
        .step = 1u,
        .trigger_area = kAreaMcNeilManorArea,
        .alt_trigger_area = kAreaMcNeilManorArea,
        .trigger_x = 54u,
        .trigger_y = 82u,
        .completion_flag = kFlagScena02ManorApproach,
        .message_id = 54u,
        .warp_area = kAreaMcNeilManorCourtyard,
        .warp_x = 49u,
        .warp_y = 75u,
    },
    {
        .step = 2u,
        .trigger_area = kAreaMcNeilManor,
        .alt_trigger_area = kAreaMcNeilManorCourtyard,
        .trigger_x = 60u,
        .trigger_y = 26u,
        .completion_flag = kFlagScena02AmalgamDefeated,
        .message_id = 41u,
        .battle_id = kEncounterAmalgam,
        .warp_area = kAreaMcNeilVillage,
        .warp_x = 32u,
        .warp_y = 22u,
    },
    {
        .step = 3u,
        .trigger_area = kAreaCedarWoodsBalioSunder,
        .alt_trigger_area = kAreaMcNeilManorRoof,
        .trigger_x = 27u,
        .trigger_y = 20u,
        .completion_flag = kFlagScena02BalioSunderAmbush,
        .secondary_flag = kFlagScena02ReiTeepoSplit,
        .message_id = 56u,
        .battle_id = kEncounterBalioSunderCapture,
        .warp_area = kAreaCedarWoodsBunyan,
        .warp_x = 79u,
        .warp_y = 26u,
        .party_preset = kPartyPresetRyuSolo,
        .palette_id = kFxFirePaletteId,
        .shake_camera = true,
    },
    {
        .step = 4u,
        .trigger_area = kAreaCedarWoodsBunyan,
        .alt_trigger_area = kAreaCedarWoodsBunyan,
        .trigger_x = 50u,
        .trigger_y = 18u,
        .completion_flag = kFlagScena02BunyanRecovered,
        .message_id = 19u,
        .warp_area = kAreaWyndiaWorldMap,
        .warp_x = 40u,
        .warp_y = 53u,
        .advance_scenario = kScenarioIdWyndia,
        .fade_out = true,
    },
}};
constexpr ScenarioTableSpec kScena02Table{
    .scenario_id = kScenarioIdMcNeilManor,
    .bgm_id = kBgmMcNeilManor,
    .beats = kScena02TableBeats,
};

constexpr std::array<ScenarioBeatSpec, 4u> kScena03TableBeats{{
    {
        .step = 1u,
        .trigger_area = kAreaWyndiaCastleBasement,
        .alt_trigger_area = kAreaWyndiaCastle,
        .trigger_x = 35u,
        .trigger_y = 45u,
        .completion_flag = kFlagScena03CastleEscaped,
        .message_id = 32u,
        .warp_area = kAreaWyndiaCastle,
        .warp_x = 41u,
        .warp_y = 39u,
        .party_preset = kPartyPresetRyuNina,
    },
    {
        .step = 2u,
        .trigger_area = kAreaWyndiaLower,
        .alt_trigger_area = kAreaWyndiaLower,
        .trigger_x = 24u,
        .trigger_y = 32u,
        .completion_flag = kFlagScena03HideSeekCleared,
        .message_id = 47u,
    },
    {
        .step = 3u,
        .trigger_area = kAreaWyndianCatacombs,
        .alt_trigger_area = kAreaWyndianCatacombs,
        .trigger_x = 16u,
        .trigger_y = 24u,
        .completion_flag = kFlagScena03CatacombsCleared,
        .message_id = 18u,
        .warp_area = kAreaWyndiaBasementTeleporter,
        .warp_x = 8u,
        .warp_y = 8u,
        .palette_id = kFxPedestalPaletteId,
    },
    {
        .step = 4u,
        .trigger_area = kAreaMountBoumoreFirst,
        .alt_trigger_area = kAreaMountBoumoreSecond,
        .trigger_x = 28u,
        .trigger_y = 22u,
        .completion_flag = kFlagScena03BoumoreCrossed,
        .message_id = 17u,
        .battle_id = kEncounterBalioSunderRescue,
        .warp_area = kAreaMomoTowerOutside,
        .warp_x = 30u,
        .warp_y = 36u,
        .advance_scenario = kScenarioIdMomoTower,
        .shake_camera = true,
    },
}};
constexpr ScenarioTableSpec kScena03Table{
    .scenario_id = kScenarioIdWyndia,
    .bgm_id = kBgmWyndia,
    .beats = kScena03TableBeats,
};

constexpr std::array<ScenarioBeatSpec, 4u> kScena04TableBeats{{
    {
        .step = 1u,
        .trigger_area = kAreaMomoTowerFirstFloor,
        .alt_trigger_area = kAreaMomoTowerOutside,
        .trigger_x = 42u,
        .trigger_y = 33u,
        .completion_flag = kFlagScena04TowerEntered,
        .message_id = 38u,
        .party_preset = kPartyPresetRyuNinaMomo,
        .palette_id = kFxTrapPaletteId,
    },
    {
        .step = 2u,
        .trigger_area = kAreaMomoTowerTop,
        .alt_trigger_area = kAreaMomoTowerTop,
        .trigger_x = 20u,
        .trigger_y = 14u,
        .completion_flag = kFlagScena04RocketLaunched,
        .warp_area = kAreaRocketLanding,
        .warp_x = 14u,
        .warp_y = 16u,
        .se_id = kSeRocketLaunch,
        .shake_camera = true,
        .fade_out = true,
    },
    {
        .step = 3u,
        .trigger_area = kAreaDump,
        .alt_trigger_area = kAreaDump,
        .trigger_x = 34u,
        .trigger_y = 28u,
        .completion_flag = kFlagScena04MutantDefeated,
        .message_id = 11u,
        .battle_id = kEncounterMutant,
        .warp_area = kAreaPlant,
        .warp_x = 68u,
        .warp_y = 33u,
    },
    {
        .step = 4u,
        .trigger_area = kAreaPlant,
        .alt_trigger_area = kAreaPlant,
        .trigger_x = 68u,
        .trigger_y = 33u,
        .completion_flag = kFlagScena04PecoBorn,
        .message_id = 75u,
        .warp_area = kAreaContestOuter,
        .warp_x = 40u,
        .warp_y = 60u,
        .party_preset = kPartyPresetWithPeco,
        .advance_scenario = kScenarioIdContest,
    },
}};
constexpr ScenarioTableSpec kScena04Table{
    .scenario_id = kScenarioIdMomoTower,
    .bgm_id = kBgmMomoTower,
    .beats = kScena04TableBeats,
};

void Scena02Init(ScenarioHost& host) {
    InitScenarioTable(host, kScena02Table);
}
void Scena02Frame(ScenarioHost& host) {
    FrameScenarioTable(host, kScena02Table);
}
i32 Scena02Probe(ScenarioHost& host, u16 x, u16 y) {
    return ProbeScenarioTable(host, kScena02Table, x, y);
}
void Scena02Dispatch(ScenarioHost& host, u8 step) {
    DispatchScenarioTable(host, kScena02Table, step);
}

void Scena03Init(ScenarioHost& host) {
    InitScenarioTable(host, kScena03Table);
}
void Scena03Frame(ScenarioHost& host) {
    FrameScenarioTable(host, kScena03Table);
}
i32 Scena03Probe(ScenarioHost& host, u16 x, u16 y) {
    return ProbeScenarioTable(host, kScena03Table, x, y);
}
void Scena03Dispatch(ScenarioHost& host, u8 step) {
    DispatchScenarioTable(host, kScena03Table, step);
}

void Scena04Init(ScenarioHost& host) {
    InitScenarioTable(host, kScena04Table);
}
void Scena04Frame(ScenarioHost& host) {
    FrameScenarioTable(host, kScena04Table);
}
i32 Scena04Probe(ScenarioHost& host, u16 x, u16 y) {
    return ProbeScenarioTable(host, kScena04Table, x, y);
}
void Scena04Dispatch(ScenarioHost& host, u8 step) {
    DispatchScenarioTable(host, kScena04Table, step);
}

} // namespace

ScenarioProgram MakeScena02Program() noexcept {
    return ScenarioProgram{
        .scenario_id = kScenarioIdMcNeilManor,
        .name = "scena02",
        .on_init = Scena02Init,
        .on_frame = Scena02Frame,
        .probe_position = Scena02Probe,
        .dispatch_state = Scena02Dispatch,
    };
}

ScenarioProgram MakeScena03Program() noexcept {
    return ScenarioProgram{
        .scenario_id = kScenarioIdWyndia,
        .name = "scena03",
        .on_init = Scena03Init,
        .on_frame = Scena03Frame,
        .probe_position = Scena03Probe,
        .dispatch_state = Scena03Dispatch,
    };
}

ScenarioProgram MakeScena04Program() noexcept {
    return ScenarioProgram{
        .scenario_id = kScenarioIdMomoTower,
        .name = "scena04",
        .on_init = Scena04Init,
        .on_frame = Scena04Frame,
        .probe_position = Scena04Probe,
        .dispatch_state = Scena04Dispatch,
    };
}

} // namespace bof3::story

// --- Late Childhood Scenarios (SCENA05..SCENA07) ---
namespace bof3::story {
namespace {

// Retail Childhood Late area IDs (SCENA05..07).
constexpr u32 kAreaDaunaMineGarr = 32u;
constexpr u32 kAreaRhapalaEntrance = 57u;
constexpr u32 kAreaMaekyssGorge = 67u;
constexpr u32 kAreaUrkanTapa = 74u;
constexpr u32 kAreaLighthouseInside = 77u;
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

constexpr std::array<ScenarioBeatSpec, 4u> kScena05TableBeats{{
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
}};
constexpr ScenarioTableSpec kScena05Table{
    .scenario_id = kScenarioIdContest,
    .bgm_id = kBgmContest,
    .beats = kScena05TableBeats,
};

constexpr std::array<ScenarioBeatSpec, 4u> kScena06TableBeats{{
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
}};
constexpr ScenarioTableSpec kScena06Table{
    .scenario_id = kScenarioIdRhapala,
    .bgm_id = kBgmRhapala,
    .beats = kScena06TableBeats,
};

constexpr std::array<ScenarioBeatSpec, 4u> kScena07TableBeats{{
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
        .party_preset = kPartyPresetRyuSolo,
        .xa_id = kXaTimeskip,
        .advance_scenario = kScenarioIdAdultMine,
        .shake_camera = true,
        .fade_out = true,
    },
}};
constexpr ScenarioTableSpec kScena07Table{
    .scenario_id = kScenarioIdAngelTower,
    .bgm_id = kBgmAngelTower,
    .beats = kScena07TableBeats,
};

void Scena05Init(ScenarioHost& host) {
    InitScenarioTable(host, kScena05Table);
}
void Scena05Frame(ScenarioHost& host) {
    FrameScenarioTable(host, kScena05Table);
}
i32 Scena05Probe(ScenarioHost& host, u16 x, u16 y) {
    return ProbeScenarioTable(host, kScena05Table, x, y);
}
void Scena05Dispatch(ScenarioHost& host, u8 step) {
    DispatchScenarioTable(host, kScena05Table, step);
}

void Scena06Init(ScenarioHost& host) {
    InitScenarioTable(host, kScena06Table);
}
void Scena06Frame(ScenarioHost& host) {
    FrameScenarioTable(host, kScena06Table);
}
i32 Scena06Probe(ScenarioHost& host, u16 x, u16 y) {
    return ProbeScenarioTable(host, kScena06Table, x, y);
}
void Scena06Dispatch(ScenarioHost& host, u8 step) {
    DispatchScenarioTable(host, kScena06Table, step);
}

void Scena07Init(ScenarioHost& host) {
    InitScenarioTable(host, kScena07Table);
}
void Scena07Frame(ScenarioHost& host) {
    FrameScenarioTable(host, kScena07Table);
}
i32 Scena07Probe(ScenarioHost& host, u16 x, u16 y) {
    return ProbeScenarioTable(host, kScena07Table, x, y);
}
void Scena07Dispatch(ScenarioHost& host, u8 step) {
    DispatchScenarioTable(host, kScena07Table, step);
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
