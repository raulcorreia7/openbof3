#include <bof3/story/childhood/area_childhood.hpp>
#include <bof3/story/childhood/scena_childhood.hpp>
#include <bof3/story/data/area_program.hpp>
#include <bof3/story/data/program_registry.hpp>
#include <bof3/story/data/scenario_program.hpp>
#include <bof3/systems/core/psx_prim_emitter.hpp>

#include <algorithm>
#include <array>
#include <cstdio>
#include <doctest/doctest.h>

namespace {

using namespace bof3;
using namespace bof3::story;

constexpr usize kNameBufLen = 16u;
constexpr usize kAct1ScenarioCount = 2u;

// Retail Childhood area IDs under test.
constexpr u32 kAreaMcNeilVillage = 0u;
constexpr u32 kAreaCedarWoodsBunyan = 8u;
constexpr u32 kAreaCedarWoodsBalioSunder = 11u;
constexpr u32 kAreaMcNeilManorArea = 15u;
constexpr u32 kAreaMcNeilManorCourtyard = 26u;
constexpr u32 kAreaMcNeilManor = 27u;
constexpr u32 kAreaDaunaMineGarr = 32u;
constexpr u32 kAreaMomoTowerFirstFloor = 40u;
constexpr u32 kAreaWyndiaCastleBasement = 41u;
constexpr u32 kAreaMomoTowerTop = 48u;
constexpr u32 kAreaPlant = 49u;
constexpr u32 kAreaDump = 52u;
constexpr u32 kAreaRocketLanding = 54u;
constexpr u32 kAreaWyndianCatacombs = 56u;
constexpr u32 kAreaMaekyssGorge = 67u;
constexpr u32 kAreaLighthouseInside = 77u;
constexpr u32 kAreaContestGarrFight = 80u;
constexpr u32 kAreaContestEmitaiFight = 81u;
constexpr u32 kAreaAngelTowerLower = 84u;
constexpr u32 kAreaAngelTowerGarrFight = 85u;
constexpr u32 kAreaFishingRhapala = 89u;
constexpr u32 kAreaMountBoumoreFirst = 99u;
constexpr u32 kAreaWyndiaBasementTeleporter = 100u;
constexpr u32 kAreaMountZubloGisshan = 103u;
constexpr u32 kAreaTidalCavesInner = 106u;

constexpr u32 kEncounterAmalgam = 12u;
constexpr u32 kXaTimeskip = 2u;
constexpr u16 kFxFirePalette = 0x0Cu;
constexpr u16 kFxPedestalPalette = 0x14u;
constexpr u16 kFxTrapPalette = 0x18u;
constexpr u16 kFxBeaconPalette = 0x1Cu;
constexpr u16 kFxSealPalette = 0x20u;
constexpr u16 kFxLavaPalette = 0x24u;
constexpr u16 kFxTidePalette = 0x28u;
constexpr u32 kEventKindMask = 0xF000u;
constexpr u32 kEventFishingKind = 0x2000u;
constexpr i32 kSampleCellX = 12;
constexpr i32 kSampleCellY = 14;
constexpr i32 kTrailCellX = 10;
constexpr i32 kTrailCellY = 12;

bool HasAction(const ScenarioHost& host, ScenarioAction::Kind kind, u32 param_a = 0u, bool check_param = false) {
    return std::ranges::any_of(host.actions, [kind, param_a, check_param](const ScenarioAction& act) {
        return act.kind == kind && (!check_param || act.param_a == param_a);
    });
}

bool HasWarp(const ScenarioHost& host, u32 area_id) {
    return std::ranges::any_of(host.actions, [area_id](const ScenarioAction& act) {
        return act.kind == ScenarioAction::Kind::WarpArea && act.area_id == area_id;
    });
}

TEST_CASE("RegisterChildhoodScenarios registers all SCENA02..07 alongside Act 1 scenarios") {
    ProgramRegistry<ScenarioProgram> reg;
    RegisterAct1ScenarioPrograms(reg);
    RegisterChildhoodScenarios(reg);

    CHECK(reg.Count() == kAct1ScenarioCount + kChildhoodScenarioCount);
    for (u32 id = kChildhoodScenarioMinId; id <= kChildhoodScenarioMaxId; ++id) {
        const auto* prog = reg.Find(id);
        REQUIRE(prog != nullptr);
        CHECK(prog->scenario_id == id);
        CHECK(prog->on_init != nullptr);
        CHECK(prog->on_frame != nullptr);
        CHECK(prog->probe_position != nullptr);
        CHECK(prog->dispatch_state != nullptr);

        std::array<char, kNameBufLen> name_buf{};
        std::snprintf(name_buf.data(), name_buf.size(), "scena%02u", id);
        CHECK(reg.FindByName(name_buf.data()) == prog);
    }
}

TEST_CASE("SCENA02 drives McNeil Manor, Amalgam, Balio & Sunder split, and Bunyan recovery") {
    ProgramRegistry<ScenarioProgram> reg;
    RegisterChildhoodScenarios(reg);
    const auto* s2 = reg.Find(kScenarioIdMcNeilManor);
    REQUIRE(s2 != nullptr);

    PsxPrimEmitter emitter;
    ScenarioHost host{};
    host.prim_emitter = &emitter;
    s2->on_init(host);
    CHECK(HasAction(host, ScenarioAction::Kind::PlayBgm));

    // Beat 1: Manor gate approach -> Courtyard warp.
    host.state.area_id = kAreaMcNeilManorArea;
    CHECK(s2->probe_position(host, 54u, 82u) == 0);
    s2->on_frame(host);
    s2->on_frame(host);
    CHECK(host.TestFlag(kFlagScena02ManorApproach));
    CHECK(HasWarp(host, kAreaMcNeilManorCourtyard));

    // Beat 2: Amalgam boss -> McNeil Village.
    host.state.area_id = kAreaMcNeilManor;
    CHECK(s2->probe_position(host, 60u, 26u) == 1);
    host.state.battle_busy = true;
    s2->on_frame(host);
    CHECK_FALSE(host.TestFlag(kFlagScena02AmalgamDefeated));
    host.state.battle_busy = false;
    s2->on_frame(host);
    CHECK(host.TestFlag(kFlagScena02AmalgamDefeated));
    CHECK(HasAction(host, ScenarioAction::Kind::StartBattle, kEncounterAmalgam, true));
    CHECK(HasWarp(host, kAreaMcNeilVillage));

    // Beat 3: Balio & Sunder ambush, fire palette FX, camera shake, Rei/Teepo split.
    host.state.area_id = kAreaCedarWoodsBalioSunder;
    CHECK(s2->probe_position(host, 27u, 20u) == 2);
    s2->on_frame(host);
    s2->on_frame(host);
    CHECK(host.TestFlag(kFlagScena02BalioSunderAmbush));
    CHECK(host.TestFlag(kFlagScena02ReiTeepoSplit));
    CHECK(emitter.CellGetPalette(27u, 20u).value_or(0u) == kFxFirePalette);
    CHECK(HasAction(host, ScenarioAction::Kind::ShakeCamera));
    CHECK(HasWarp(host, kAreaCedarWoodsBunyan));

    // Beat 4: Bunyan recovery -> advance to SCENA03 Wyndia.
    host.state.area_id = kAreaCedarWoodsBunyan;
    CHECK(s2->probe_position(host, 50u, 18u) == 3);
    s2->on_frame(host);
    s2->on_frame(host);
    CHECK(host.TestFlag(kFlagScena02BunyanRecovered));
    CHECK(HasAction(host, ScenarioAction::Kind::AdvanceScenario, kScenarioIdWyndia, true));
}

TEST_CASE("SCENA03 through SCENA07 drive Wyndia, Momo's Tower, Arena, Rhapala, and Angel Tower timeskip") {
    ProgramRegistry<ScenarioProgram> reg;
    RegisterChildhoodScenarios(reg);

    PsxPrimEmitter emitter;
    ScenarioHost host{};
    host.prim_emitter = &emitter;

    // SCENA03: Wyndia Castle escape, Catacombs pedestal FX, Mt. Boumore -> SCENA04.
    const auto* s3 = reg.Find(kScenarioIdWyndia);
    REQUIRE(s3 != nullptr);
    s3->on_init(host);
    host.state.area_id = kAreaWyndiaCastleBasement;
    CHECK(s3->probe_position(host, 35u, 45u) == 0);
    s3->on_frame(host);
    s3->on_frame(host);
    CHECK(host.TestFlag(kFlagScena03CastleEscaped));

    host.state.area_id = kAreaWyndianCatacombs;
    CHECK(s3->probe_position(host, 16u, 24u) == 2);
    s3->on_frame(host);
    s3->on_frame(host);
    CHECK(host.TestFlag(kFlagScena03CatacombsCleared));
    CHECK(emitter.CellGetPalette(16u, 24u).value_or(0u) == kFxPedestalPalette);
    CHECK(HasWarp(host, kAreaWyndiaBasementTeleporter));

    host.state.area_id = kAreaMountBoumoreFirst;
    CHECK(s3->probe_position(host, 28u, 22u) == 3);
    s3->on_frame(host);
    s3->on_frame(host);
    CHECK(host.TestFlag(kFlagScena03BoumoreCrossed));
    CHECK(HasAction(host, ScenarioAction::Kind::AdvanceScenario, kScenarioIdMomoTower, true));

    // SCENA04: Momo's Tower trap floor, Rocket launch, Dump Mutant, Plant Peco -> SCENA05.
    const auto* s4 = reg.Find(kScenarioIdMomoTower);
    REQUIRE(s4 != nullptr);
    s4->on_init(host);
    host.state.area_id = kAreaMomoTowerFirstFloor;
    CHECK(s4->probe_position(host, 42u, 33u) == 0);
    s4->on_frame(host);
    s4->on_frame(host);
    CHECK(host.TestFlag(kFlagScena04TowerEntered));
    CHECK(emitter.CellGetPalette(42u, 33u).value_or(0u) == kFxTrapPalette);

    host.state.area_id = kAreaMomoTowerTop;
    CHECK(s4->probe_position(host, 20u, 14u) == 1);
    s4->on_frame(host);
    CHECK(host.TestFlag(kFlagScena04RocketLaunched));
    CHECK(HasWarp(host, kAreaRocketLanding));

    host.state.area_id = kAreaDump;
    CHECK(s4->probe_position(host, 34u, 28u) == 2);
    s4->on_frame(host);
    s4->on_frame(host);
    CHECK(host.TestFlag(kFlagScena04MutantDefeated));
    CHECK(HasWarp(host, kAreaPlant));

    host.state.area_id = kAreaPlant;
    CHECK(s4->probe_position(host, 68u, 33u) == 3);
    s4->on_frame(host);
    s4->on_frame(host);
    CHECK(host.TestFlag(kFlagScena04PecoBorn));
    CHECK(HasAction(host, ScenarioAction::Kind::AdvanceScenario, kScenarioIdContest, true));

    // SCENA05: Arena Emitai, Garr joins, Maekyss Gorge Stallion -> SCENA06.
    const auto* s5 = reg.Find(kScenarioIdContest);
    REQUIRE(s5 != nullptr);
    s5->on_init(host);
    host.state.area_id = kAreaContestEmitaiFight;
    CHECK(s5->probe_position(host, 53u, 7u) == 1);
    s5->on_frame(host);
    s5->on_frame(host);
    CHECK(host.TestFlag(kFlagScena05EmitaiDefeated));

    host.state.area_id = kAreaContestGarrFight;
    CHECK(s5->probe_position(host, 40u, 20u) == 2);
    s5->on_frame(host);
    s5->on_frame(host);
    CHECK(host.TestFlag(kFlagScena05GarrJoined));
    CHECK(HasWarp(host, kAreaMaekyssGorge));

    host.state.area_id = kAreaMaekyssGorge;
    CHECK(s5->probe_position(host, 29u, 52u) == 3);
    s5->on_frame(host);
    s5->on_frame(host);
    CHECK(host.TestFlag(kFlagScena05StallionDefeated));
    CHECK(HasAction(host, ScenarioAction::Kind::AdvanceScenario, kScenarioIdRhapala, true));

    // SCENA06: Lighthouse beacon, Mt. Zublo Gisshan -> SCENA07.
    const auto* s6 = reg.Find(kScenarioIdRhapala);
    REQUIRE(s6 != nullptr);
    s6->on_init(host);
    host.state.area_id = kAreaLighthouseInside;
    CHECK(s6->probe_position(host, 22u, 18u) == 1);
    s6->on_frame(host);
    s6->on_frame(host);
    CHECK(host.TestFlag(kFlagScena06BeaconLit));
    CHECK(emitter.CellGetPalette(22u, 18u).value_or(0u) == kFxBeaconPalette);

    host.state.area_id = kAreaMountZubloGisshan;
    CHECK(s6->probe_position(host, 16u, 32u) == 3);
    s6->on_frame(host);
    s6->on_frame(host);
    CHECK(host.TestFlag(kFlagScena06ZubloCleared));
    CHECK(HasAction(host, ScenarioAction::Kind::AdvanceScenario, kScenarioIdAngelTower, true));

    // SCENA07: Angel Tower door & Garr duel -> Adult Mine timeskip (SCENA08).
    const auto* s7 = reg.Find(kScenarioIdAngelTower);
    REQUIRE(s7 != nullptr);
    s7->on_init(host);
    host.state.area_id = kAreaAngelTowerLower;
    CHECK(s7->probe_position(host, 30u, 24u) == 2);
    s7->on_frame(host);
    s7->on_frame(host);
    CHECK(host.TestFlag(kFlagScena07TowerDoorOpened));
    CHECK(emitter.CellGetPalette(30u, 24u).value_or(0u) == kFxSealPalette);

    host.state.area_id = kAreaAngelTowerGarrFight;
    CHECK(s7->probe_position(host, 37u, 28u) == 3);
    s7->on_frame(host);
    s7->on_frame(host);
    CHECK(host.TestFlag(kFlagScena07ChildhoodComplete));
    CHECK(HasWarp(host, kAreaDaunaMineGarr));
    CHECK(HasAction(host, ScenarioAction::Kind::StartXa, kXaTimeskip, true));
    CHECK(HasAction(host, ScenarioAction::Kind::AdvanceScenario, kScenarioIdAdultMine, true));
}

TEST_CASE("RegisterChildhoodAreas registers all 80 area036..area115 handlers and executes shared FX") {
    ProgramRegistry<AreaProgram> reg;
    RegisterAct1AreaPrograms(reg);
    RegisterChildhoodAreas(reg);

    CHECK(reg.Count() == kAct1AreaCount + kChildhoodAreaCount);

    PsxPrimEmitter emitter;
    for (const u32 id : {kChildhoodAreaMinId, kAreaMomoTowerFirstFloor, kChildhoodAreaMaxId}) {
        const auto* prog = reg.Find(id);
        REQUIRE(prog != nullptr);
        CHECK(prog->area_id == id);
        CHECK_FALSE(prog->display_name.empty());
        CHECK(prog->on_enter != nullptr);
        CHECK(prog->on_tick != nullptr);
        CHECK(prog->on_area_script != nullptr);

        std::array<char, kNameBufLen> name_buf{};
        std::snprintf(name_buf.data(), name_buf.size(), "area%03u", id);
        CHECK(reg.FindByName(name_buf.data()) == prog);

        AreaScriptContext ctx{};
        ctx.area_id = id;
        ctx.player_cell_x = kSampleCellX;
        ctx.player_cell_y = kSampleCellY;
        ctx.prim_emitter = &emitter;
        prog->on_enter(ctx);
        prog->on_tick(ctx);
        CHECK_FALSE(ctx.triggered_events.empty());
    }

    // Verify specific Childhood area script palette FX, wall trails, and fishing ticks.
    AreaScriptContext fx_ctx{};
    fx_ctx.prim_emitter = &emitter;

    fx_ctx.area_id = kAreaMomoTowerFirstFloor;
    (void)reg.Find(kAreaMomoTowerFirstFloor)->on_area_script(fx_ctx, 1u);
    CHECK(emitter.CellGetPalette(42u, 33u).value_or(0u) == kFxPedestalPalette);

    fx_ctx.area_id = kAreaLighthouseInside;
    (void)reg.Find(kAreaLighthouseInside)->on_area_script(fx_ctx, 1u);
    CHECK(emitter.CellGetPalette(22u, 18u).value_or(0u) == kFxBeaconPalette);

    fx_ctx.area_id = kAreaAngelTowerLower;
    (void)reg.Find(kAreaAngelTowerLower)->on_area_script(fx_ctx, 1u);
    CHECK(emitter.CellGetPalette(30u, 24u).value_or(0u) == kFxSealPalette);

    fx_ctx.area_id = kAreaMountZubloGisshan;
    (void)reg.Find(kAreaMountZubloGisshan)->on_area_script(fx_ctx, 1u);
    CHECK(emitter.CellGetPalette(16u, 32u).value_or(0u) == kFxLavaPalette);

    fx_ctx.area_id = kAreaTidalCavesInner;
    (void)reg.Find(kAreaTidalCavesInner)->on_area_script(fx_ctx, 1u);
    CHECK(emitter.CellGetPalette(24u, 18u).value_or(0u) == kFxTidePalette);

    fx_ctx.area_id = kAreaFishingRhapala;
    fx_ctx.triggered_events.clear();
    reg.Find(kAreaFishingRhapala)->on_tick(fx_ctx);
    REQUIRE_FALSE(fx_ctx.triggered_events.empty());
    CHECK((fx_ctx.triggered_events.back() & kEventKindMask) == kEventFishingKind);

    fx_ctx.area_id = kAreaContestGarrFight;
    fx_ctx.player_cell_x = kTrailCellX;
    fx_ctx.player_cell_y = kTrailCellY;
    reg.Find(kAreaContestGarrFight)->on_tick(fx_ctx);
    CHECK(emitter.CellGetPalette(static_cast<u16>(kTrailCellX), static_cast<u16>(kTrailCellY)).has_value());
}

} // namespace
