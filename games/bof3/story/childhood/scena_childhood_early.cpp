// [bof3:mcneil_manor] Source: SCENA02..SCENA04 (emi/scenario/scena02..04/00 :: Scene_CheckManorStep,
// Scene_CheckWyndiaStep, Scene_CheckTowerStep)
#include "scena_childhood_internal.hpp"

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

constexpr u32 kPartyPresetRyuNina = 2u;
constexpr u32 kPartyPresetRyuNinaMomo = 3u;
constexpr u32 kPartyPresetWithPeco = 4u;

constexpr u16 kFxFirePaletteId = 0x0Cu;
constexpr u16 kFxPedestalPaletteId = 0x14u;
constexpr u16 kFxTrapPaletteId = 0x18u;

constexpr internal::ChildhoodScenarioTable kScena02Table{
    .scenario_id = kScenarioIdMcNeilManor,
    .bgm_id = kBgmMcNeilManor,
    .beats = {{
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
            .party_preset = internal::kPartyPresetRyuSolo,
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
    }},
};

constexpr internal::ChildhoodScenarioTable kScena03Table{
    .scenario_id = kScenarioIdWyndia,
    .bgm_id = kBgmWyndia,
    .beats = {{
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
    }},
};

constexpr internal::ChildhoodScenarioTable kScena04Table{
    .scenario_id = kScenarioIdMomoTower,
    .bgm_id = kBgmMomoTower,
    .beats = {{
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
    }},
};

void StartBeatEffects(ScenarioHost& host, const internal::ChildhoodBeatDef& beat) {
    if (beat.palette_id != internal::kNoPalette) {
        if (host.prim_emitter != nullptr) {
            host.prim_emitter->CellSetPalette(beat.trigger_x, beat.trigger_y, static_cast<u16>(beat.palette_id));
        }
        host.Emit(ScenarioAction{
            .kind = ScenarioAction::Kind::SetCellPalette,
            .param_a = beat.trigger_x,
            .param_b = beat.trigger_y,
            .param_c = beat.palette_id,
        });
    }
    if (beat.shake_camera) {
        host.Emit(ScenarioAction{.kind = ScenarioAction::Kind::ShakeCamera, .param_a = 1u});
    }
    if (beat.se_id != internal::kNoSe) {
        host.Emit(ScenarioAction{.kind = ScenarioAction::Kind::PlaySe, .param_a = beat.se_id});
    }
    if (beat.message_id != internal::kNoMessage) {
        host.Emit(ScenarioAction{
            .kind = ScenarioAction::Kind::RequestMessage,
            .area_id = beat.trigger_area,
            .param_a = beat.message_id,
        });
    }
    if (beat.battle_id != internal::kNoBattle) {
        host.Emit(ScenarioAction{
            .kind = ScenarioAction::Kind::StartBattle,
            .area_id = beat.trigger_area,
            .param_a = beat.battle_id,
        });
    }
}

void CompleteBeat(ScenarioHost& host, const internal::ChildhoodBeatDef& beat) {
    host.SetFlag(beat.completion_flag, true);
    if (beat.secondary_flag != 0u) {
        host.SetFlag(beat.secondary_flag, true);
    }
    if (beat.party_preset != internal::kNoPartyPreset) {
        host.Emit(ScenarioAction{.kind = ScenarioAction::Kind::SetupParty, .param_a = beat.party_preset});
    }
    if (beat.fade_out) {
        host.Emit(ScenarioAction{.kind = ScenarioAction::Kind::FadeOut});
    }
    if (beat.xa_id != internal::kNoXa) {
        host.Emit(ScenarioAction{.kind = ScenarioAction::Kind::StartXa, .param_a = beat.xa_id});
    }
    if (beat.warp_area != internal::kNoWarp) {
        host.Emit(ScenarioAction{
            .kind = ScenarioAction::Kind::WarpArea,
            .area_id = beat.warp_area,
            .param_a = beat.warp_x,
            .param_b = beat.warp_y,
        });
    }
    if (beat.advance_scenario != internal::kNoAdvance) {
        host.Emit(ScenarioAction{.kind = ScenarioAction::Kind::AdvanceScenario, .param_a = beat.advance_scenario});
    }
    host.state.script_active = false;
    host.state.step = 0u;
    host.state.sub_step = 0u;
}

void Scena02Init(ScenarioHost& host) {
    internal::InitChildhoodTable(host, kScena02Table);
}
void Scena02Frame(ScenarioHost& host) {
    internal::FrameChildhoodTable(host, kScena02Table);
}
i32 Scena02Probe(ScenarioHost& host, u16 x, u16 y) {
    return internal::ProbeChildhoodTable(host, kScena02Table, x, y);
}
void Scena02Dispatch(ScenarioHost& host, u8 step) {
    internal::DispatchChildhoodTable(host, kScena02Table, step);
}

void Scena03Init(ScenarioHost& host) {
    internal::InitChildhoodTable(host, kScena03Table);
}
void Scena03Frame(ScenarioHost& host) {
    internal::FrameChildhoodTable(host, kScena03Table);
}
i32 Scena03Probe(ScenarioHost& host, u16 x, u16 y) {
    return internal::ProbeChildhoodTable(host, kScena03Table, x, y);
}
void Scena03Dispatch(ScenarioHost& host, u8 step) {
    internal::DispatchChildhoodTable(host, kScena03Table, step);
}

void Scena04Init(ScenarioHost& host) {
    internal::InitChildhoodTable(host, kScena04Table);
}
void Scena04Frame(ScenarioHost& host) {
    internal::FrameChildhoodTable(host, kScena04Table);
}
i32 Scena04Probe(ScenarioHost& host, u16 x, u16 y) {
    return internal::ProbeChildhoodTable(host, kScena04Table, x, y);
}
void Scena04Dispatch(ScenarioHost& host, u8 step) {
    internal::DispatchChildhoodTable(host, kScena04Table, step);
}

} // namespace

namespace internal {

void InitChildhoodTable(ScenarioHost& host, const ChildhoodScenarioTable& table) {
    host.state.scenario_id = static_cast<u8>(table.scenario_id);
    host.state.step = 0u;
    host.state.sub_step = 0u;
    host.state.timer = 0u;
    host.state.script_vars.fill(0u);
    host.state.script_active = false;
    host.Emit(ScenarioAction{.kind = ScenarioAction::Kind::PlayBgm, .param_a = table.bgm_id});
}

void DispatchChildhoodTable(ScenarioHost& host, const ChildhoodScenarioTable& table, u8 step) {
    for (const auto& beat : table.beats) {
        if (beat.step != step) {
            continue;
        }
        if (host.state.sub_step == 0u) {
            StartBeatEffects(host, beat);
            host.state.sub_step = 1u;
            if (beat.battle_id == kNoBattle && beat.message_id == kNoMessage) {
                CompleteBeat(host, beat);
            }
        } else {
            const bool waiting = (beat.battle_id != kNoBattle && host.state.battle_busy) ||
                                 (beat.message_id != kNoMessage && host.state.message_busy);
            if (!waiting) {
                CompleteBeat(host, beat);
            }
        }
        return;
    }
}

i32 ProbeChildhoodTable(ScenarioHost& host, const ChildhoodScenarioTable& table, u16 x, u16 y) {
    for (usize i = 0u; i < table.beats.size(); ++i) {
        const auto& beat = table.beats[i];
        const bool area_match = host.state.area_id == beat.trigger_area || host.state.area_id == beat.alt_trigger_area;
        if (area_match && !host.TestFlag(beat.completion_flag) && x == beat.trigger_x && y == beat.trigger_y) {
            host.state.step = beat.step;
            host.state.sub_step = 0u;
            host.state.script_active = true;
            return static_cast<i32>(i);
        }
    }
    return -1;
}

void FrameChildhoodTable(ScenarioHost& host, const ChildhoodScenarioTable& table) {
    ++host.state.frame_count;
    if (host.state.step != 0u) {
        DispatchChildhoodTable(host, table, host.state.step);
    }
}

} // namespace internal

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
