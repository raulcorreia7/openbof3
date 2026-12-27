#include <bof3/story/areas/area.hpp>
#include <bof3/story/registry.hpp>
#include <bof3/story/scenarios/scenario.hpp>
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
constexpr u32 kAreaMomoTowerFirstFloor = Id(Area::MomoTowerFirstFloor);
constexpr u32 kAreaLighthouseInside = Id(Area::LighthouseInside);
constexpr u32 kAreaContestGarrFight = Id(Area::ContestGarrFight);
constexpr u32 kAreaAngelTowerLower = Id(Area::AngelTowerLower);
constexpr u32 kAreaFishingRhapala = 89u;
constexpr u32 kAreaMountZubloGisshan = Id(Area::MountZubloGisshan);
constexpr u32 kAreaTidalCavesInner = Id(Area::TidalCavesInner);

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

bool HasWarp(const ScenarioHost& host, Area area) {
    return std::ranges::any_of(host.actions, [area](const ScenarioAction& act) {
        return act.kind == ScenarioAction::Kind::WarpArea && act.area_id == Id(area);
    });
}

TEST_CASE("RegisterChildhoodScenarios registers all SCENA02..07 alongside Act 1 scenarios") {
    ProgramRegistry<ScenarioProgram> reg;
    RegisterAct1ScenarioPrograms(reg);
    RegisterChildhoodScenarios(reg);

    CHECK(reg.Count() == kAct1ScenarioCount + kChildhoodScenarioCount);
    for (u32 id = Id(Chapter::McNeilManor); id <= Id(Chapter::AngelTower); ++id) {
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
    const auto* s2 = reg.Find(Chapter::McNeilManor);
    REQUIRE(s2 != nullptr);

    PsxPrimEmitter emitter;
    ScenarioHost host{};
    host.prim_emitter = &emitter;
    s2->on_init(host);
    CHECK(HasAction(host, ScenarioAction::Kind::PlayBgm));

    // Beat 1: Manor gate approach -> Courtyard warp.
    host.state.area_id = Id(Area::McNeilManorArea);
    CHECK(s2->probe_position(host, 54u, 82u) == 0);
    s2->on_frame(host);
    s2->on_frame(host);
    CHECK(host.HasFlag(StoryFlag::ManorApproach));
    CHECK(HasWarp(host, Area::McNeilManorCourtyard));

    // Beat 2: Amalgam boss -> McNeil Village.
    host.state.area_id = Id(Area::McNeilManor);
    CHECK(s2->probe_position(host, 60u, 26u) == 1);
    host.state.battle_busy = true;
    s2->on_frame(host);
    CHECK_FALSE(host.HasFlag(StoryFlag::AmalgamDefeated));
    host.state.battle_busy = false;
    s2->on_frame(host);
    CHECK(host.HasFlag(StoryFlag::AmalgamDefeated));
    CHECK(HasAction(host, ScenarioAction::Kind::StartBattle, Id(Encounter::Amalgam), true));
    CHECK(HasWarp(host, Area::McNeilVillage));

    // Beat 3: Balio & Sunder ambush, fire palette FX, camera shake, Rei/Teepo split.
    host.state.area_id = Id(Area::CedarWoodsBalioSunder);
    CHECK(s2->probe_position(host, 27u, 20u) == 2);
    s2->on_frame(host);
    s2->on_frame(host);
    CHECK(host.HasFlag(StoryFlag::BalioSunderAmbush));
    CHECK(host.HasFlag(StoryFlag::ReiTeepoSplit));
    CHECK(emitter.CellGetPalette(27u, 20u).value_or(0u) == kFxFirePalette);
    CHECK(HasAction(host, ScenarioAction::Kind::ShakeCamera));
    CHECK(HasWarp(host, Area::CedarWoodsBunyan));

    // Beat 4: Bunyan recovery -> advance to SCENA03 Wyndia.
    host.state.area_id = Id(Area::CedarWoodsBunyan);
    CHECK(s2->probe_position(host, 50u, 18u) == 3);
    s2->on_frame(host);
    s2->on_frame(host);
    CHECK(host.HasFlag(StoryFlag::BunyanRecovered));
    CHECK(HasAction(host, ScenarioAction::Kind::AdvanceScenario, Id(Chapter::Wyndia), true));
}

TEST_CASE("SCENA03 through SCENA07 drive Wyndia, Momo's Tower, Arena, Rhapala, and Angel Tower timeskip") {
    ProgramRegistry<ScenarioProgram> reg;
    RegisterChildhoodScenarios(reg);

    PsxPrimEmitter emitter;
    ScenarioHost host{};
    host.prim_emitter = &emitter;

    // SCENA03: Wyndia Castle escape, Catacombs pedestal FX, Mt. Boumore -> SCENA04.
    const auto* s3 = reg.Find(Chapter::Wyndia);
    REQUIRE(s3 != nullptr);
    s3->on_init(host);
    host.state.area_id = Id(Area::WyndiaCastleBasement);
    CHECK(s3->probe_position(host, 35u, 45u) == 0);
    s3->on_frame(host);
    s3->on_frame(host);
    CHECK(host.HasFlag(StoryFlag::CastleEscaped));

    host.state.area_id = Id(Area::WyndianCatacombs);
    CHECK(s3->probe_position(host, 16u, 24u) == 2);
    s3->on_frame(host);
    s3->on_frame(host);
    CHECK(host.HasFlag(StoryFlag::CatacombsCleared));
    CHECK(emitter.CellGetPalette(16u, 24u).value_or(0u) == kFxPedestalPalette);
    CHECK(HasWarp(host, Area::WyndiaBasementTeleporter));

    host.state.area_id = Id(Area::MountBoumoreFirst);
    CHECK(s3->probe_position(host, 28u, 22u) == 3);
    s3->on_frame(host);
    s3->on_frame(host);
    CHECK(host.HasFlag(StoryFlag::BoumoreCrossed));
    CHECK(HasAction(host, ScenarioAction::Kind::AdvanceScenario, Id(Chapter::MomoTower), true));

    // SCENA04: Momo's Tower trap floor, Rocket launch, Dump Mutant, Plant Peco -> SCENA05.
    const auto* s4 = reg.Find(Chapter::MomoTower);
    REQUIRE(s4 != nullptr);
    s4->on_init(host);
    host.state.area_id = Id(Area::MomoTowerFirstFloor);
    CHECK(s4->probe_position(host, 42u, 33u) == 0);
    s4->on_frame(host);
    s4->on_frame(host);
    CHECK(host.HasFlag(StoryFlag::TowerEntered));
    CHECK(emitter.CellGetPalette(42u, 33u).value_or(0u) == kFxTrapPalette);

    host.state.area_id = Id(Area::MomoTowerTop);
    CHECK(s4->probe_position(host, 20u, 14u) == 1);
    s4->on_frame(host);
    CHECK(host.HasFlag(StoryFlag::RocketLaunched));
    CHECK(HasWarp(host, Area::RocketLanding));

    host.state.area_id = Id(Area::Dump);
    CHECK(s4->probe_position(host, 34u, 28u) == 2);
    s4->on_frame(host);
    s4->on_frame(host);
    CHECK(host.HasFlag(StoryFlag::MutantDefeated));
    CHECK(HasWarp(host, Area::Plant));

    host.state.area_id = Id(Area::Plant);
    CHECK(s4->probe_position(host, 68u, 33u) == 3);
    s4->on_frame(host);
    s4->on_frame(host);
    CHECK(host.HasFlag(StoryFlag::PecoBorn));
    CHECK(HasAction(host, ScenarioAction::Kind::AdvanceScenario, Id(Chapter::Contest), true));

    // SCENA05: Arena Emitai, Garr joins, Maekyss Gorge Stallion -> SCENA06.
    const auto* s5 = reg.Find(Chapter::Contest);
    REQUIRE(s5 != nullptr);
    s5->on_init(host);
    host.state.area_id = Id(Area::ContestEmitaiFight);
    CHECK(s5->probe_position(host, 53u, 7u) == 1);
    s5->on_frame(host);
    s5->on_frame(host);
    CHECK(host.HasFlag(StoryFlag::EmitaiDefeated));

    host.state.area_id = Id(Area::ContestGarrFight);
    CHECK(s5->probe_position(host, 40u, 20u) == 2);
    s5->on_frame(host);
    s5->on_frame(host);
    CHECK(host.HasFlag(StoryFlag::GarrJoined));
    CHECK(HasWarp(host, Area::MaekyssGorge));

    host.state.area_id = Id(Area::MaekyssGorge);
    CHECK(s5->probe_position(host, 29u, 52u) == 3);
    s5->on_frame(host);
    s5->on_frame(host);
    CHECK(host.HasFlag(StoryFlag::StallionDefeated));
    CHECK(HasAction(host, ScenarioAction::Kind::AdvanceScenario, Id(Chapter::Rhapala), true));

    // SCENA06: Lighthouse beacon, Mt. Zublo Gisshan -> SCENA07.
    const auto* s6 = reg.Find(Chapter::Rhapala);
    REQUIRE(s6 != nullptr);
    s6->on_init(host);
    host.state.area_id = Id(Area::LighthouseInside);
    CHECK(s6->probe_position(host, 22u, 18u) == 1);
    s6->on_frame(host);
    s6->on_frame(host);
    CHECK(host.HasFlag(StoryFlag::BeaconLit));
    CHECK(emitter.CellGetPalette(22u, 18u).value_or(0u) == kFxBeaconPalette);

    host.state.area_id = Id(Area::MountZubloGisshan);
    CHECK(s6->probe_position(host, 16u, 32u) == 3);
    s6->on_frame(host);
    s6->on_frame(host);
    CHECK(host.HasFlag(StoryFlag::ZubloCleared));
    CHECK(HasAction(host, ScenarioAction::Kind::AdvanceScenario, Id(Chapter::AngelTower), true));

    // SCENA07: Angel Tower door & Garr duel -> Adult Mine timeskip (SCENA08).
    const auto* s7 = reg.Find(Chapter::AngelTower);
    REQUIRE(s7 != nullptr);
    s7->on_init(host);
    host.state.area_id = Id(Area::AngelTowerLower);
    CHECK(s7->probe_position(host, 30u, 24u) == 2);
    s7->on_frame(host);
    s7->on_frame(host);
    CHECK(host.HasFlag(StoryFlag::TowerDoorOpened));
    CHECK(emitter.CellGetPalette(30u, 24u).value_or(0u) == kFxSealPalette);

    host.state.area_id = Id(Area::AngelTowerGarrFight);
    CHECK(s7->probe_position(host, 37u, 28u) == 3);
    s7->on_frame(host);
    s7->on_frame(host);
    CHECK(host.HasFlag(StoryFlag::ChildhoodComplete));
    CHECK(HasWarp(host, Area::DaunaMineGarr));
    CHECK(HasAction(host, ScenarioAction::Kind::StartXa, kXaTimeskip, true));
    CHECK(HasAction(host, ScenarioAction::Kind::AdvanceScenario, Id(Chapter::AdultTimeskip), true));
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
