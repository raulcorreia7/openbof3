#include <bof3/story/areas/area.hpp>
#include <bof3/story/encounters/battle_flow.hpp>
#include <bof3/story/encounters/bosses.hpp>
#include <bof3/story/encounters/characters.hpp>
#include <bof3/story/encounters/spells.hpp>
#include <bof3/story/registry.hpp>
#include <bof3/story/scenarios/scenario.hpp>
#include <bof3/story/source_catalog.hpp>
#include <bof3/systems/battle/combat_resolver.hpp>
#include <bof3/systems/battle/command_ring.hpp>
#include <bof3/systems/battle/turn_scheduler.hpp>
#include <bof3/systems/core/psx_prim_emitter.hpp>

#include <algorithm>
#include <array>
#include <cstdio>
#include <doctest/doctest.h>
#include <format>
#include <vector>

namespace {

using namespace ::core;
using ::core::literals::operator""_id;
using namespace bof3;
using namespace bof3::battle;
using namespace bof3::story;
using namespace bof3::story::battle;
using namespace bof3::story::boss;
using bof3::story::PsxPrimEmitter;
using bof3::story::PsxPrimKind;
using namespace bof3::story::spells;

constexpr usize kNameBufLen = 16u;
constexpr usize kAct1ScenarioCount = 2u;
constexpr u32 kXaTimeskip = 2u;
constexpr u16 kFxFirePalette = 0x0Cu;
constexpr u16 kFxPedestalPalette = 0x14u;
constexpr u16 kFxTrapPalette = 0x18u;
constexpr u16 kFxBeaconPalette = 0x1Cu;
constexpr u16 kFxSealPalette = 0x20u;
constexpr u16 kFxLavaPalette = 0x24u;
constexpr u16 kFxTidePalette = 0x28u;
constexpr u32 kAreaFishingRhapala = 89u;
constexpr u32 kEventKindMask = 0xF000u;
constexpr u32 kEventFishingKind = 0x2000u;
constexpr u32 kSampleZenny = 45000u;
constexpr u32 kSampleGeneMask = 0x3FFFFu;
constexpr u32 kSampleMasterMask = 0x0FFFu;
constexpr u32 kSampleCreditsLines = 4u;
constexpr u32 kPadR1Trigger = 0x0800u;
constexpr u16 kDesertStepClockDelta = 16u;

constexpr std::array<u32, kBossCount> kExpectedBossIds{{
    1u,  2u,  4u,  7u,  8u,  12u, 13u, 14u, 15u, 17u, 18u, 21u, 22u, 23u, 24u, 25u, 28u, 29u,
    30u, 31u, 32u, 33u, 34u, 35u, 36u, 37u, 38u, 40u, 42u, 49u, 50u, 51u, 52u, 54u, 55u,
}};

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

void RunBeat(const ScenarioProgram& prog, ScenarioHost& host, Area area, u16 x, u16 y, i32 expected_probe, u32 frames) {
    host.state.area_id = Id(area);
    CHECK(prog.Probe(host, x, y) == expected_probe);
    for (u32 i = 0u; i < frames; ++i) {
        prog.Tick(host);
    }
}

BattlerId SpawnBattler(BattleRoster& roster, bool is_ally, u8 slot, i64 hp, i64 ap, i64 pwr, i64 def, i64 agi,
                       i64 intel, u32 enemy_id = 0u, u32 char_id = 0u, i64 lvl = 5) {
    BattleActor actor{};
    actor.identity.character_id = char_id;
    actor.combatant = Combatant{.slot = slot, .enemy_id = enemy_id, .is_ally = is_ally};
    actor.vitals = party::Vitals{.hp = hp, .ap = ap};
    const party::BaseAttributes base{
        .level = lvl,
        .max_hp = hp,
        .max_ap = ap,
        .power = pwr,
        .defense = def,
        .agility = agi,
        .intelligence = intel,
        .crit_rate = 6.0,
        .evasion = 0.0,
        .accuracy = 100.0,
    };
    actor.base = base;
    actor.stats = party::ResolvedAttributes{
        .level = lvl,
        .max_hp = hp,
        .max_ap = ap,
        .power = pwr,
        .defense = def,
        .agility = agi,
        .intelligence = intel,
        .crit_rate = 6.0,
        .evasion = 0.0,
        .accuracy = 100.0,
    };
    actor.dirty_stats = false;
    return roster.CreateActor(std::move(actor));
}

struct SpellSweepResult {
    u32 impacts = 0u;
    usize prims = 0u;
    bool shook = false;
    bool faded = false;
};

SpellSweepResult RunSpellSweep(const SpellProgram& prog, SpellState& ctx, PsxPrimEmitter& emitter) {
    SpellSweepResult out{};
    BeginSpell(ctx, prog, {0.0f, 0.0f, 0.0f}, {2.0f, 0.0f, 0.0f}, &emitter);
    for (u16 t = 0u; t < prog.total_ticks; ++t) {
        emitter.BeginFrame();
        const SpellStepResult step = prog.on_tick(prog, ctx);
        CHECK(emitter.PrimitiveCount() > 0u);
        out.prims += emitter.PrimitiveCount();
        if (step.impact_now) {
            ++out.impacts;
            CHECK(ctx.tick == prog.impact_tick);
        }
        out.shook = out.shook || step.camera_shook;
        out.faded = out.faded || step.palette_faded;
    }
    return out;
}

void VerifyBossPhasesAndReplay(const BossEncounter& prog) {
    PsxPrimEmitter emitter_a;
    BossState ctx_a{};
    ctx_a.prim_emitter = &emitter_a;
    prog.on_init(prog, ctx_a);
    CHECK(ctx_a.part_count == prog.part_count);

    emitter_a.BeginFrame();
    prog.on_tick(prog, ctx_a);
    CHECK(ctx_a.phase_tier == 1u);
    const usize prims_p1 = emitter_a.PrimitiveCount();
    CHECK(prims_p1 > 0u);

    for (usize i = 0u; i < ctx_a.part_count; ++i) {
        if (prog.parts[i].targetable) ctx_a.parts[i].hp = 500;
    }
    emitter_a.BeginFrame();
    prog.on_tick(prog, ctx_a);
    CHECK(ctx_a.phase_tier == 2u);

    for (usize i = 0u; i < ctx_a.part_count; ++i) {
        if (prog.parts[i].targetable) ctx_a.parts[i].hp = 200;
    }
    emitter_a.BeginFrame();
    prog.on_tick(prog, ctx_a);
    CHECK(ctx_a.phase_tier == 3u);
    if (prog.has_retreat_hp) CHECK(ctx_a.retreat_triggered);

    CHECK(prog.on_ending(prog, ctx_a, BossRules::kBattleResultVictory, 0u).exit != BossEndingExit::None);
    CHECK(prog.on_ending(prog, ctx_a, 0u, 0u).exit != BossEndingExit::None);

    PsxPrimEmitter emitter_b;
    BossState ctx_b{};
    ctx_b.prim_emitter = &emitter_b;
    prog.on_init(prog, ctx_b);
    emitter_b.BeginFrame();
    prog.on_tick(prog, ctx_b);
    CHECK(emitter_b.PrimitiveCount() == prims_p1);
    CHECK(ctx_b.phase_tier == 1u);
}

GameContent MakeStatusSpellContent() {
    GameContent content{};
    content.abilities.push_back(Ability{.name = "Sleep",
                                        .id = bof3::battle::kAbilitySleep,
                                        .cost = 2u,
                                        .power = 0u,
                                        .elements = 0u,
                                        .type = 0u,
                                        .flags = 1u << 2u,
                                        .ability_flags = 0u});
    content.abilities.push_back(Ability{.name = "Purify",
                                        .id = bof3::battle::kAbilityPurify,
                                        .cost = 2u,
                                        .power = 0u,
                                        .elements = 0u,
                                        .type = 1u,
                                        .flags = 0u,
                                        .ability_flags = 0u});
    content.abilities.push_back(Ability{.name = "Might",
                                        .id = bof3::battle::kAbilityMight,
                                        .cost = 2u,
                                        .power = 0u,
                                        .elements = 0u,
                                        .type = 1u,
                                        .flags = 0u,
                                        .ability_flags = 0u});
    content.abilities.push_back(Ability{.name = "Flare",
                                        .id = 91u,
                                        .cost = 3u,
                                        .power = 18u,
                                        .elements = 1u,
                                        .type = 2u,
                                        .flags = 0u,
                                        .ability_flags = 0u});
    return content;
}

TEST_CASE("RegisterChildhoodScenarios registers SCENA02..07 alongside Act 1") {
    ProgramRegistry<ScenarioProgram> reg;
    RegisterAct1ScenarioPrograms(reg);
    RegisterChildhoodScenarios(reg);
    CHECK(reg.Count() == kAct1ScenarioCount + kChildhoodScenarioCount);

    for (u32 id = Id(Chapter::McNeilManor); id <= Id(Chapter::AngelTower); ++id) {
        const auto* prog = reg.Find(id);
        REQUIRE(prog != nullptr);
        CHECK(prog->scenario_id == id);
        CHECK_FALSE(prog->beats.empty());
        CHECK(prog->on_init == nullptr);
        CHECK(prog->on_frame == nullptr);
        CHECK(prog->probe_position == nullptr);
        CHECK(prog->dispatch_state == nullptr);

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
    s2->Init(host);
    CHECK(HasAction(host, ScenarioAction::Kind::PlayBgm));

    RunBeat(*s2, host, Area::McNeilManorArea, 54u, 82u, 0, 2u);
    CHECK(host.HasFlag(StoryFlag::ManorApproach));
    CHECK(HasWarp(host, Area::McNeilManorCourtyard));

    host.state.battle_busy = true;
    RunBeat(*s2, host, Area::McNeilManor, 60u, 26u, 1, 1u);
    CHECK_FALSE(host.HasFlag(StoryFlag::AmalgamDefeated));
    host.state.battle_busy = false;
    s2->Tick(host);
    CHECK(host.HasFlag(StoryFlag::AmalgamDefeated));
    CHECK(HasAction(host, ScenarioAction::Kind::StartBattle, Id(Encounter::Amalgam), true));
    CHECK(HasWarp(host, Area::McNeilVillage));

    RunBeat(*s2, host, Area::CedarWoodsBalioSunder, 27u, 20u, 2, 2u);
    CHECK(host.HasFlag(StoryFlag::BalioSunderAmbush));
    CHECK(host.HasFlag(StoryFlag::ReiTeepoSplit));
    CHECK(emitter.CellGetPalette(27u, 20u).value_or(0u) == kFxFirePalette);
    CHECK(HasAction(host, ScenarioAction::Kind::ShakeCamera));
    CHECK(HasWarp(host, Area::CedarWoodsBunyan));

    RunBeat(*s2, host, Area::CedarWoodsBunyan, 50u, 18u, 3, 2u);
    CHECK(host.HasFlag(StoryFlag::BunyanRecovered));
    CHECK(HasAction(host, ScenarioAction::Kind::AdvanceScenario, Id(Chapter::Wyndia), true));
}

TEST_CASE("SCENA03 and SCENA04 drive Wyndia, Catacombs, Momo Tower, Dump, and Plant") {
    ProgramRegistry<ScenarioProgram> reg;
    RegisterChildhoodScenarios(reg);
    PsxPrimEmitter emitter;
    ScenarioHost host{};
    host.prim_emitter = &emitter;

    const auto* s3 = reg.Find(Chapter::Wyndia);
    REQUIRE(s3 != nullptr);
    s3->Init(host);
    RunBeat(*s3, host, Area::WyndiaCastleBasement, 35u, 45u, 0, 2u);
    CHECK(host.HasFlag(StoryFlag::CastleEscaped));
    RunBeat(*s3, host, Area::WyndianCatacombs, 16u, 24u, 2, 2u);
    CHECK(host.HasFlag(StoryFlag::CatacombsCleared));
    CHECK(emitter.CellGetPalette(16u, 24u).value_or(0u) == kFxPedestalPalette);
    CHECK(HasWarp(host, Area::WyndiaBasementTeleporter));
    RunBeat(*s3, host, Area::MountBoumoreFirst, 28u, 22u, 3, 2u);
    CHECK(host.HasFlag(StoryFlag::BoumoreCrossed));
    CHECK(HasAction(host, ScenarioAction::Kind::AdvanceScenario, Id(Chapter::MomoTower), true));

    const auto* s4 = reg.Find(Chapter::MomoTower);
    REQUIRE(s4 != nullptr);
    s4->Init(host);
    RunBeat(*s4, host, Area::MomoTowerFirstFloor, 42u, 33u, 0, 2u);
    CHECK(host.HasFlag(StoryFlag::TowerEntered));
    CHECK(emitter.CellGetPalette(42u, 33u).value_or(0u) == kFxTrapPalette);
    RunBeat(*s4, host, Area::MomoTowerTop, 20u, 14u, 1, 1u);
    CHECK(host.HasFlag(StoryFlag::RocketLaunched));
    CHECK(HasWarp(host, Area::RocketLanding));
    RunBeat(*s4, host, Area::Dump, 34u, 28u, 2, 2u);
    CHECK(host.HasFlag(StoryFlag::MutantDefeated));
    CHECK(HasWarp(host, Area::Plant));
    RunBeat(*s4, host, Area::Plant, 68u, 33u, 3, 2u);
    CHECK(host.HasFlag(StoryFlag::PecoBorn));
    CHECK(HasAction(host, ScenarioAction::Kind::AdvanceScenario, Id(Chapter::Contest), true));
}

TEST_CASE("SCENA05 through SCENA07 drive Arena, Rhapala Lighthouse, and Angel Tower timeskip") {
    ProgramRegistry<ScenarioProgram> reg;
    RegisterChildhoodScenarios(reg);
    PsxPrimEmitter emitter;
    ScenarioHost host{};
    host.prim_emitter = &emitter;

    const auto* s5 = reg.Find(Chapter::Contest);
    REQUIRE(s5 != nullptr);
    s5->Init(host);
    RunBeat(*s5, host, Area::ContestEmitaiFight, 53u, 7u, 1, 2u);
    CHECK(host.HasFlag(StoryFlag::EmitaiDefeated));
    RunBeat(*s5, host, Area::ContestGarrFight, 40u, 20u, 2, 2u);
    CHECK(host.HasFlag(StoryFlag::GarrJoined));
    CHECK(HasWarp(host, Area::MaekyssGorge));
    RunBeat(*s5, host, Area::MaekyssGorge, 29u, 52u, 3, 2u);
    CHECK(host.HasFlag(StoryFlag::StallionDefeated));
    CHECK(HasAction(host, ScenarioAction::Kind::AdvanceScenario, Id(Chapter::Rhapala), true));

    const auto* s6 = reg.Find(Chapter::Rhapala);
    REQUIRE(s6 != nullptr);
    s6->Init(host);
    RunBeat(*s6, host, Area::LighthouseInside, 22u, 18u, 1, 2u);
    CHECK(host.HasFlag(StoryFlag::BeaconLit));
    CHECK(emitter.CellGetPalette(22u, 18u).value_or(0u) == kFxBeaconPalette);
    RunBeat(*s6, host, Area::MountZubloGisshan, 16u, 32u, 3, 2u);
    CHECK(host.HasFlag(StoryFlag::ZubloCleared));
    CHECK(HasAction(host, ScenarioAction::Kind::AdvanceScenario, Id(Chapter::AngelTower), true));

    const auto* s7 = reg.Find(Chapter::AngelTower);
    REQUIRE(s7 != nullptr);
    s7->Init(host);
    RunBeat(*s7, host, Area::AngelTowerLower, 30u, 24u, 2, 2u);
    CHECK(host.HasFlag(StoryFlag::TowerDoorOpened));
    CHECK(emitter.CellGetPalette(30u, 24u).value_or(0u) == kFxSealPalette);
    RunBeat(*s7, host, Area::AngelTowerGarrFight, 37u, 28u, 3, 2u);
    CHECK(host.HasFlag(StoryFlag::ChildhoodComplete));
    CHECK(HasWarp(host, Area::DaunaMineGarr));
    CHECK(HasAction(host, ScenarioAction::Kind::StartXa, kXaTimeskip, true));
    CHECK(HasAction(host, ScenarioAction::Kind::AdvanceScenario, Id(Chapter::AdultTimeskip), true));
}

TEST_CASE("RegisterChildhoodAreas registers 80 area036..area115 handlers and runs shared FX") {
    ProgramRegistry<AreaProgram> reg;
    RegisterAct1AreaPrograms(reg);
    RegisterChildhoodAreas(reg);
    CHECK(reg.Count() == kAct1AreaCount + kChildhoodAreaCount);

    PsxPrimEmitter emitter;
    for (const u32 id : {kChildhoodAreaMinId, Id(Area::MomoTowerFirstFloor), kChildhoodAreaMaxId}) {
        const auto* prog = reg.Find(id);
        REQUIRE(prog != nullptr);
        CHECK_FALSE(prog->display_name.empty());
        CHECK(reg.FindByName(std::format("area{:03}", id)) == prog);
        AreaScriptContext ctx{.area_id = id, .player_cell_x = 12, .player_cell_y = 14, .prim_emitter = &emitter};
        prog->on_enter(ctx);
        prog->on_tick(ctx);
        CHECK_FALSE(ctx.triggered_events.empty());
    }

    AreaScriptContext fx{.prim_emitter = &emitter};
    const std::array<std::tuple<u32, u16, u16, u16>, 5> fx_cases{{
        {Id(Area::MomoTowerFirstFloor), 42u, 33u, kFxPedestalPalette},
        {Id(Area::LighthouseInside), 22u, 18u, kFxBeaconPalette},
        {Id(Area::AngelTowerLower), 30u, 24u, kFxSealPalette},
        {Id(Area::MountZubloGisshan), 16u, 32u, kFxLavaPalette},
        {Id(Area::TidalCavesInner), 24u, 18u, kFxTidePalette},
    }};
    for (const auto& [area_id, cx, cy, pal] : fx_cases) {
        fx.area_id = area_id;
        (void)reg.Find(area_id)->on_area_script(fx, 1u);
        CHECK(emitter.CellGetPalette(cx, cy).value_or(0u) == pal);
    }

    fx.area_id = kAreaFishingRhapala;
    fx.triggered_events.clear();
    reg.Find(kAreaFishingRhapala)->on_tick(fx);
    REQUIRE_FALSE(fx.triggered_events.empty());
    CHECK((fx.triggered_events.back() & kEventKindMask) == kEventFishingKind);

    fx.area_id = Id(Area::ContestGarrFight);
    fx.player_cell_x = 10;
    fx.player_cell_y = 12;
    reg.Find(fx.area_id)->on_tick(fx);
    CHECK(emitter.CellGetPalette(10u, 12u).has_value());
}

TEST_CASE("RegisterAdultScenarios registers all 12 SCENA08..SCENA19 programs") {
    ProgramRegistry<ScenarioProgram> reg;
    RegisterAdultScenarios(reg);
    CHECK(reg.Count() == kAdultScenarioCount);

    for (u32 id = Id(Chapter::AdultTimeskip); id <= Id(Chapter::NewGamePlus); ++id) {
        const auto* prog = reg.Find(id);
        REQUIRE(prog != nullptr);
        CHECK(reg.FindByName(std::format("scena{:02}", id)) == prog);
        PsxPrimEmitter emitter;
        ScenarioHost host{};
        host.prim_emitter = &emitter;
        prog->on_init(host);
        CHECK(host.state.scenario_id == static_cast<u8>(id));
        CHECK_FALSE(host.actions.empty());
        prog->on_frame(host);
        CHECK(host.state.frame_count == 1u);
    }
}

TEST_CASE("Adult campaign SCENA08..SCENA14 covers timeskip, factory, Gaist, Shisu, Black Ship, Dragnier, Caer Xhan") {
    ProgramRegistry<ScenarioProgram> reg;
    RegisterAdultScenarios(reg);
    PsxPrimEmitter emitter;
    ScenarioHost host{};
    host.prim_emitter = &emitter;

    const auto* s08 = reg.Find(Chapter::AdultTimeskip);
    s08->on_init(host);
    host.state.battle_busy = false;
    RunBeat(*s08, host, Area::DaunaMineAdult, 51u, 39u, 0, 2u);
    CHECK(host.HasFlag(StoryFlag::AdultZombieDragonCleared));
    CHECK(emitter.PrimitiveCount() > 0u);
    RunBeat(*s08, host, Area::OgreRoad, 47u, 31u, 1, 2u);
    CHECK(host.HasFlag(StoryFlag::AdultReiReunited));
    RunBeat(*s08, host, Area::GarrTemple, 28u, 3u, 2, 1u);
    CHECK(host.HasFlag(StoryFlag::AdultGarrTempleCleared));
    CHECK(HasAction(host, ScenarioAction::Kind::AdvanceScenario, Id(Chapter::HiddenFactory), true));

    const auto* s09 = reg.Find(Chapter::HiddenFactory);
    s09->on_init(host);
    RunBeat(*s09, host, Area::HiddenFactorySlug, 18u, 14u, 0, 2u);
    CHECK(host.HasFlag(StoryFlag::HiddenFactoryCleared));
    RunBeat(*s09, host, Area::YggdrasilWyndia, 24u, 16u, 1, 1u);
    CHECK(host.HasFlag(StoryFlag::YggdrasilCommuneDone));

    const auto* s10 = reg.Find(Chapter::SeaAndGuild);
    s10->on_init(host);
    RunBeat(*s10, host, Area::CliffGaist, 20u, 12u, 0, 2u);
    CHECK(host.HasFlag(StoryFlag::GaistDefeated));
    host.state.script_vars[0] = 2u;
    RunBeat(*s10, host, Area::SteelGrave, 32u, 18u, 1, 1u);
    CHECK_FALSE(host.HasFlag(StoryFlag::ShipPartsComplete));
    host.state.script_vars[0] = 5u;
    RunBeat(*s10, host, Area::SteelGrave, 32u, 18u, 1, 1u);
    CHECK(host.HasFlag(StoryFlag::ShipPartsComplete));

    const auto* s11 = reg.Find(Chapter::ShisuVoyage);
    s11->on_init(host);
    RunBeat(*s11, host, Area::ParchShisu, 14u, 10u, 0, 1u);
    CHECK(host.HasFlag(StoryFlag::ShisuDishServed));
    RunBeat(*s11, host, Area::ZigBoat, 16u, 20u, 1, 1u);
    CHECK(host.HasFlag(StoryFlag::ZigBoatCrossed));

    const auto* s12 = reg.Find(Chapter::BlackShip);
    s12->on_init(host);
    RunBeat(*s12, host, Area::BlackShipBoost, 22u, 12u, 0, 12u);
    CHECK(host.HasFlag(StoryFlag::BlackShipBoostCleared));
    RunBeat(*s12, host, Area::BlackShipAmmonite, 26u, 18u, 1, 2u);
    CHECK(host.HasFlag(StoryFlag::AmmoniteDefeated));

    const auto* s13 = reg.Find(Chapter::Dragnier);
    s13->on_init(host);
    RunBeat(*s13, host, Area::ContainerYard, 30u, 16u, 0, 1u);
    CHECK(host.HasFlag(StoryFlag::ContainerYardCleared));
    RunBeat(*s13, host, Area::DragnierElder, 15u, 33u, 1, 2u);
    CHECK(host.HasFlag(StoryFlag::DragnierElderDefeated));

    const auto* s14 = reg.Find(Chapter::DesertCaerXhan);
    s14->on_init(host);
    RunBeat(*s14, host, Area::Oasis, 24u, 23u, 0, 1u);
    RunBeat(*s14, host, Area::DesertManmo, 22u, 16u, 1, 2u);
    CHECK(host.HasFlag(StoryFlag::DesertCrossed));
    RunBeat(*s14, host, Area::CaerXhanLift, 18u, 12u, 2, 1u);
    CHECK(host.HasFlag(StoryFlag::CaerXhanLiftCleared));
    CHECK(HasAction(host, ScenarioAction::Kind::AdvanceScenario, Id(Chapter::MyriaStation), true));
}

TEST_CASE("SCENA15..SCENA19 cover Accept Bad Ending, Refuse Good Ending, Credits, Clear Save, and NG+") {
    ProgramRegistry<ScenarioProgram> reg;
    RegisterAdultScenarios(reg);

    // Accept Myria (Bad Ending).
    {
        PsxPrimEmitter emitter;
        ScenarioHost host{};
        host.prim_emitter = &emitter;
        const auto* s15 = reg.Find(Chapter::MyriaStation);
        s15->on_init(host);
        host.state.script_vars[0] = Id(MyriaEndingChoice::Accept);
        RunBeat(*s15, host, Area::MyriaStationRoom, 49u, 40u, 2, 1u);
        CHECK(host.HasFlag(StoryFlag::EndingBadAccepted));
        CHECK_FALSE(host.HasFlag(StoryFlag::MyriaFinalDefeated));
        CHECK(emitter.ActivePaletteFadeCount() == 1u);
        CHECK(HasAction(host, ScenarioAction::Kind::FadeOut));
    }

    // Refuse Myria -> Final Boss -> Credits -> Clear Save -> NG+.
    PsxPrimEmitter emitter;
    ScenarioHost host{};
    host.prim_emitter = &emitter;
    const auto* s15 = reg.Find(Chapter::MyriaStation);
    s15->on_init(host);
    RunBeat(*s15, host, Area::MyriaChimera, 20u, 18u, 0, 2u);
    CHECK(host.HasFlag(StoryFlag::MyriaChimeraDefeated));
    RunBeat(*s15, host, Area::EdenTeepo, 24u, 14u, 1, 2u);
    CHECK(host.HasFlag(StoryFlag::MyriaTeepoDefeated));
    host.state.script_vars[0] = Id(MyriaEndingChoice::Refuse);
    RunBeat(*s15, host, Area::MyriaStationRoom, 49u, 40u, 2, 5u);
    CHECK(host.HasFlag(StoryFlag::MyriaFinalDefeated));
    CHECK(host.HasFlag(StoryFlag::MyriaEscapeComplete));
    CHECK(HasAction(host, ScenarioAction::Kind::AdvanceScenario, Id(Chapter::EndingCredits), true));

    const auto* s17 = reg.Find(Chapter::EndingCredits);
    s17->on_init(host);
    host.state.script_vars[0] = static_cast<u8>(kSampleCreditsLines);
    host.SetFlag(10u, true);
    host.SetFlag(22u, true);
    for (u32 i = 0u; i < 5u; ++i) s17->on_frame(host);
    CHECK(host.HasFlag(StoryFlag::EndingGoodComplete));
    for (u32 i = 0u; i < kSampleCreditsLines; ++i) s17->on_frame(host);
    CHECK(host.HasFlag(StoryFlag::CreditsRollComplete));
    s17->on_frame(host);
    CHECK(host.HasFlag(StoryFlag::ClearSaveComplete));
    CHECK_FALSE(host.TestFlag(10u));
    CHECK_FALSE(host.TestFlag(22u));
    s17->on_frame(host);
    CHECK(HasAction(host, ScenarioAction::Kind::AdvanceScenario, Id(Chapter::NewGamePlus), true));

    EndingCreditsState credits{.total_lines = kSampleCreditsLines};
    emitter.BeginFrame();
    u32 ticks = 0u;
    while (!StepEndingCredits(credits, &emitter)) ++ticks;
    CHECK(credits.finished);
    CHECK(credits.line_index == kSampleCreditsLines);
    CHECK(ticks == (kSampleCreditsLines * kCreditsLayout.line_height_px) - 1u);
    CHECK(emitter.PrimitiveCount() > 0u);
}

TEST_CASE("SCENA16/18/19 handle palette restore, rematch, and NewGame+ carry-over") {
    ProgramRegistry<ScenarioProgram> reg;
    RegisterAdultScenarios(reg);
    PsxPrimEmitter emitter;
    ScenarioHost host{};
    host.prim_emitter = &emitter;

    const auto* s16 = reg.Find(Chapter::AdultTransition);
    s16->on_init(host);
    CHECK(s16->probe_position(host, 10u, 10u) == 0);
    s16->on_frame(host);

    const auto* s18 = reg.Find(Chapter::PostGameRematch);
    s18->on_init(host);
    RunBeat(*s18, host, Area::MyriaStationRoom, 49u, 40u, 0, 2u);

    const auto* s19 = reg.Find(Chapter::NewGamePlus);
    s19->on_init(host);
    host.state.pressed_mask = kPadR1Trigger;
    RunBeat(*s19, host, kClearSave.spawn.area, 15u, 33u, 3, 1u);
    CHECK(host.HasFlag(StoryFlag::NewGamePlusArmed));

    const NewGamePlusResult ngp = BuildNewGamePlusCarryover(host, {
                                                                      .clear_count = 1u,
                                                                      .zenny = kSampleZenny,
                                                                      .unlocked_gene_mask = kSampleGeneMask,
                                                                      .unlocked_master_mask = kSampleMasterMask,
                                                                  });
    CHECK(ngp.start_scenario_id == Id(Chapter::DaunaMine));
    CHECK(ngp.start_area_id == Id(Area::DaunaMineEntrance));
    CHECK(ngp.clear_count == 2u);
    CHECK(ngp.zenny == kSampleZenny);
    CHECK(ngp.unlocked_gene_mask == kSampleGeneMask);
    CHECK(ngp.unlocked_master_mask == kSampleMasterMask);
    CHECK(ngp.clear_flag_set);
    CHECK(host.HasFlag(StoryFlag::ClearSaveComplete));
    CHECK_FALSE(host.HasFlag(StoryFlag::MyriaFinalDefeated));
    CHECK_FALSE(host.HasFlag(StoryFlag::DesertCrossed));
}

TEST_CASE("RegisterAdultAreas registers all 85 area116..area200 handlers") {
    ProgramRegistry<AreaProgram> reg;
    RegisterAdultAreas(reg);
    CHECK(reg.Count() == kAdultAreaCount);

    for (const u32 id : {kAdultAreaMinId, Id(Area::ParchShisu), Id(Area::DesertOfDeath), kAdultAreaMaxId}) {
        const auto* area = reg.Find(id);
        REQUIRE(area != nullptr);
        CHECK(reg.FindByName(std::format("area{:03}", id)) == area);
        CHECK_FALSE(area->display_name.empty());
        PsxPrimEmitter emitter;
        AreaScriptContext ctx{.area_id = id, .prim_emitter = &emitter};
        area->on_enter(ctx);
        area->on_tick(ctx);
        (void)area->on_area_script(ctx, 1u);
        CHECK(ctx.frame_count == 1u);
        CHECK_FALSE(ctx.triggered_events.empty());
    }

    CHECK(reg.Find(Area::ParchShisu)->display_name == "Parch");
    CHECK(reg.Find(Area::ContainerYard)->display_name == "Container Yard");
    CHECK(reg.Find(Area::CaerXhanLift)->display_name == "Caer Xhan Lift Area");
    CHECK(reg.Find(Area::MyriaStationRoom)->display_name == "Myria Station Myria Room");
    CHECK(reg.Find(Area::DesertOfDeath)->display_name == "Desert of Death Map");
    CHECK(reg.Find(Area::EndGameSave)->display_name == "End Game Save");
    CHECK(reg.Find(Area::EndGameEpilogue)->display_name == "End Game Epilogue");
}

TEST_CASE("area130 Shisu cooking and area189 Desert of Death compass match retail") {
    ShisuCookingState perfect{};
    ShisuAddIngredient(perfect, ShisuIngredient::Horseradish);
    ShisuAddIngredient(perfect, ShisuIngredient::Mackerel);
    ShisuAddIngredient(perfect, ShisuIngredient::Angler);
    ShisuAddIngredient(perfect, ShisuIngredient::Vinegar);
    ShisuAddIngredient(perfect, ShisuIngredient::ShalySeed);
    CHECK(ShisuEvaluateDish(perfect) == ShisuDishGrade::Perfect);
    CHECK(perfect.parch_ring_active);
    CHECK(perfect.shaly_seed_count == 1u);

    PsxPrimEmitter emitter;
    EmitShisuParchSpinFx(perfect, &emitter);
    CHECK(emitter.PrimitiveCount() == 2u);

    ShisuCookingState good{};
    ShisuAddIngredient(good, ShisuIngredient::Horseradish);
    ShisuAddIngredient(good, ShisuIngredient::Mackerel);
    ShisuAddIngredient(good, ShisuIngredient::Vinegar);
    CHECK(ShisuEvaluateDish(good) == ShisuDishGrade::Good);

    ShisuCookingState failed{};
    ShisuAddIngredient(failed, ShisuIngredient::Horseradish);
    ShisuAddIngredient(failed, ShisuIngredient::BadHerb);
    CHECK(ShisuEvaluateDish(failed) == ShisuDishGrade::Failed);

    CHECK(ClassifyDesertSky(0u) == DesertSkyPhase::Night);
    CHECK(ClassifyDesertSky(kDesert.dawn_tick) == DesertSkyPhase::Dawn);
    CHECK(ClassifyDesertSky(kDesert.day_tick) == DesertSkyPhase::Day);
    CHECK(ClassifyDesertSky(kDesert.dusk_tick) == DesertSkyPhase::Dusk);

    DesertNavState nav{.camera_yaw = kDesert.north_star_angle};
    const DesertStarCompass view = ComputeDesertCompass(nav);
    CHECK(view.north_star.visible);
    CHECK(view.north_star.screen_x == 160);
    CHECK(view.evening_star.visible);
    CHECK_FALSE(view.fake_star.visible);

    emitter.BeginFrame();
    StepDesertNavigation(nav, -1, -1, kDesertStepClockDelta, &emitter);
    CHECK(nav.water == kDesert.initial_water - kDesert.night_water_drain);
    CHECK(emitter.PrimitiveCount() > 0u);

    emitter.BeginFrame();
    nav.clock = kDesert.day_tick;
    const u16 before_day = nav.water;
    StepDesertNavigation(nav, 0, -1, kDesertStepClockDelta, &emitter);
    CHECK(nav.water == before_day - kDesert.day_water_drain);
    CHECK(emitter.PrimitiveCount() == 0u);

    nav.water = 1u;
    StepDesertNavigation(nav, 0, 0, kDesertStepClockDelta, &emitter);
    CHECK(nav.water == 0u);
    CHECK(nav.hp_drain_ticks == 0u);
    CHECK(nav.fatigue_hits == 0u);
    // Retail 4-HP / 1-fatigue dehydration cycle once dry.
    for (u32 i = 0u; i < 4u; ++i) StepDesertNavigation(nav, 0, 0, 1u, nullptr);
    CHECK(nav.hp_drain_ticks == 4u);
    CHECK(nav.fatigue_hits == 0u);
    StepDesertNavigation(nav, 0, 0, 1u, nullptr);
    CHECK(nav.fatigue_hits == 1u);

    // +8 transition water bonus on day/night boundary when water > 0.
    DesertNavState trans{};
    trans.clock = static_cast<u16>(kDesert.day_tick - 1u);
    trans.water = 50u;
    StepDesertNavigation(trans, 0, 0, 1u, nullptr);
    CHECK(trans.water == static_cast<u16>(50u + kDesert.transition_water_bonus - kDesert.day_water_drain));

    // Toroidal wrap, 16-way movement, 6 treasure flags, facing jitter, and fix_desert_notes toggle.
    DesertNavState wrap{};
    wrap.cell_x = kDesert.min_x;
    StepDesertNavigation(wrap, -1, 0, 1u, nullptr);
    CHECK(wrap.cell_x == kDesert.max_x);
    StepDesertFacingMove(wrap, 2u, 1u, nullptr); // North (16-way)
    CHECK(wrap.facing == 2u);
    CHECK(DesertTreasureFlagAt(0x0B, 0x0F) == 0x75u);
    CHECK(DesertTreasureFlagAt(0x14, 0x14) == 0x8Eu);
    wrap.cell_x = 0x0B;
    wrap.cell_y = 0x0F;
    StepDesertNavigation(wrap, 0, 0, 1u, nullptr);
    CHECK((wrap.treasure_flags_mask & 1u) != 0u);
    CHECK(ApplyDesertFacingJitter(0u, 0u) == 15u);
    CHECK(ApplyDesertFacingJitter(0u, 2u) == 1u);
    CHECK(DesertDirectionsNote(false) != DesertDirectionsNote(true));
    CHECK(DesertDirectionsNote(true).find("North") != StrView::npos);

    // DesertOfDeath state persists across Area::DesertOfDeath ticks in AreaScriptContext.
    ProgramRegistry<AreaProgram> adult_reg;
    RegisterAdultAreas(adult_reg);
    const auto* desert_area = adult_reg.Find(Area::DesertOfDeath);
    REQUIRE(desert_area != nullptr);
    AreaScriptContext dctx{.area_id = Id(Area::DesertOfDeath), .prim_emitter = &emitter};
    desert_area->Enter(dctx);
    CHECK(dctx.desert_nav.initialized);
    const u16 water_start = dctx.desert_nav.water;
    desert_area->Tick(dctx);
    desert_area->Tick(dctx);
    CHECK(dctx.desert_nav.clock == 2u);
    CHECK(dctx.desert_nav.water == water_start - 2u * kDesert.night_water_drain);

    nav.cell_x = kDesert.manmo_min_x;
    nav.cell_y = kDesert.manmo_max_y;
    StepDesertNavigation(nav, 0, 0, kDesert.day_length, &emitter);
    CHECK(nav.manmo_triggered);
    CHECK(nav.days_elapsed >= 1u);

    // Myria overlay part preservation: parts[3] (overlay_layer=true) stays inactive in phase 1 and activates in phase
    // 2+.
    ProgramRegistry<boss::BossEncounter> boss_reg;
    boss::RegisterAllBosses(boss_reg);
    const auto* myria = boss_reg.Find(55u);
    REQUIRE(myria != nullptr);
    CHECK(myria->part_count == 4u);
    CHECK(myria->parts[3].overlay_layer);
    boss::BossState myria_ctx{};
    myria->on_init(*myria, myria_ctx);
    myria->on_tick(*myria, myria_ctx);
    CHECK(myria_ctx.phase_tier == 1u);
    CHECK_FALSE(myria_ctx.parts[3].alive); // Overlay part must NOT be alive in phase 1
    myria_ctx.parts[2].hp = myria_ctx.parts[2].max_hp / 2;
    myria->on_tick(*myria, myria_ctx);
    CHECK(myria_ctx.phase_tier >= 2u);
    CHECK(myria_ctx.parts[3].alive); // Overlay activates in phase 2+
}

TEST_CASE("All 124/124 retail bmagic overlays register, hit on schedule, and replay deterministically") {
    ProgramRegistry<SpellProgram> reg;
    RegisterAllSpells(reg);
    REQUIRE(reg.Count() == kSpellCount);

    std::array<bool, 7u> seen_categories{};
    std::array<bool, 4u> seen_abrs{};
    for (const auto& entry : reg.Entries()) {
        const SpellProgram& prog = entry.program;
        REQUIRE(reg.Find(prog.magic_id) == &prog);
        REQUIRE(reg.FindByName(prog.name) == &prog);
        seen_categories[static_cast<usize>(prog.category)] = true;
        seen_abrs[static_cast<usize>(prog.abr)] = true;

        PsxPrimEmitter em_a;
        PsxPrimEmitter em_b;
        SpellState ctx_a{};
        SpellState ctx_b{};
        const auto run_a = RunSpellSweep(prog, ctx_a, em_a);
        CHECK(ctx_a.finished);
        CHECK(run_a.impacts == 1u);
        CHECK(run_a.prims >= prog.total_ticks);
        CHECK(em_a.ActivePaletteFadeCount() == 0u);
        CHECK(ctx_a.camera_pitch == kDefaultSpellCameraPitch);
        if (prog.has_camera_shake) CHECK(run_a.shook);
        if (prog.has_palette_fade) CHECK(run_a.faded);

        std::vector<sdk::MeshVertex> verts;
        std::vector<u32> indices;
        std::vector<sdk::MeshDraw> draws;
        em_a.FlushToMeshDraws(verts, indices, draws);
        CHECK_FALSE(verts.empty());
        CHECK_FALSE(indices.empty());
        CHECK_FALSE(draws.empty());

        const auto run_b = RunSpellSweep(prog, ctx_b, em_b);
        CHECK(run_b.prims == run_a.prims);
        CHECK(ctx_b.tick == ctx_a.tick);
        CHECK(ctx_b.impact_fired == ctx_a.impact_fired);
    }
    for (bool seen : seen_categories) CHECK(seen);
    for (bool seen : seen_abrs) CHECK(seen);
}

TEST_CASE("bmagic Whelp Breath, Dragon Transform (Kaiser/Tiamat), and Boss Signature camera shake parity") {
    ProgramRegistry<SpellProgram> reg;
    RegisterAllSpells(reg);

    const auto* whelp = reg.Find(20u);
    REQUIRE(whelp != nullptr);
    PsxPrimEmitter emitter;
    SpellState ctx{};
    BeginSpell(ctx, *whelp, {0.0f, 0.0f, 0.0f}, {3.0f, 0.0f, 0.0f}, &emitter);
    bool saw_sprt = false;
    for (u16 t = 0u; t < whelp->total_ticks; ++t) {
        emitter.BeginFrame();
        (void)whelp->on_tick(*whelp, ctx);
        for (const auto& p : emitter.Primitives()) {
            if (p.kind == PsxPrimKind::Sprt) saw_sprt = true;
        }
    }
    CHECK(ctx.whelp_stream.task_signal == 1u);
    CHECK(saw_sprt);

    const auto* shift = reg.Find(131u);
    const auto* revert = reg.Find(151u);
    REQUIRE(shift != nullptr);
    REQUIRE(revert != nullptr);
    CHECK(shift->uses_dragon_archive);
    CHECK(revert->uses_dragon_archive);

    BeginSpell(ctx, *shift, {0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 0.0f}, &emitter);
    ctx.dragon_form = spells::DragonForm::Kaiser;
    emitter.BeginFrame();
    (void)shift->on_tick(*shift, ctx);
    const u64 kaiser_tex = emitter.Primitives()[0].texture_id;

    BeginSpell(ctx, *shift, {0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 0.0f}, &emitter);
    ctx.dragon_form = spells::DragonForm::Tiamat;
    emitter.BeginFrame();
    (void)shift->on_tick(*shift, ctx);
    CHECK(kaiser_tex != emitter.Primitives()[0].texture_id);

    for (u32 id : {53u, 222u, 226u}) {
        const auto* boss_spell = reg.Find(id);
        REQUIRE(boss_spell != nullptr);
        CHECK(boss_spell->has_camera_shake);
        BeginSpell(ctx, *boss_spell, {0.0f, 0.0f, 0.0f}, {2.0f, 0.0f, 0.0f}, &emitter);
        emitter.BeginFrame();
        CHECK(boss_spell->on_tick(*boss_spell, ctx).camera_shook);
        CHECK(ctx.camera_pitch == static_cast<i16>(kDefaultSpellCameraPitch + kSpellCameraShakeDelta));
    }
}

TEST_CASE("All 35/35 retail boss overlays register, transition phases, and replay deterministically") {
    ProgramRegistry<BossEncounter> reg;
    RegisterAllBosses(reg);
    REQUIRE(reg.Count() == kBossCount);

    for (u32 boss_id : kExpectedBossIds) {
        const auto* prog = reg.Find(boss_id);
        REQUIRE(prog != nullptr);
        REQUIRE(reg.FindByName(prog->name) == prog);
        VerifyBossPhasesAndReplay(*prog);
    }
}

TEST_CASE("Multi-part bosses, boss001 floor charring, boss013 clamp, boss034 Mikba, and boss055 Myria") {
    ProgramRegistry<BossEncounter> reg;
    RegisterAllBosses(reg);

    for (u32 id : {1u, 2u, 13u, 24u, 31u, 34u, 37u, 51u, 52u, 54u, 55u}) {
        REQUIRE(reg.Find(id) != nullptr);
        CHECK(reg.Find(id)->part_count >= 2u);
    }

    // boss001 floor charring.
    PsxPrimEmitter em1;
    BossState c1{.prim_emitter = &em1};
    const auto* b001 = reg.Find(1u);
    b001->on_init(*b001, c1);
    b001->on_event(*b001, c1, BossEvent::ActionStart, 0u, kGaryMogu.whelp_breath_ability);
    CHECK(c1.parts[0].hp == 1);
    CHECK(c1.parts[1].hp == 1);
    CHECK(em1.CellGetPalette(kGaryMogu.gary_cell, kGaryMogu.charred_palette).value_or(0u) == kGaryMogu.charred_palette);
    CHECK(em1.CellGetPalette(kGaryMogu.floor_cell, kGaryMogu.charred_palette).value_or(0u) ==
          kGaryMogu.charred_palette);

    // boss013 Balio & Sunder capture HP clamp + defeat ToArea.
    BossState c13{};
    const auto* b013 = reg.Find(13u);
    b013->on_init(*b013, c13);
    c13.boss_flags = 1u;
    c13.parts[0].hp = 0;
    c13.parts[1].hp = -50;
    b013->on_tick(*b013, c13);
    CHECK(c13.parts[0].hp == 1);
    CHECK(c13.parts[1].hp == 1);
    CHECK(c13.parts[0].alive);
    CHECK(c13.parts[1].alive);
    const BossEndingDecision d13 = b013->on_ending(*b013, c13, 0u, 0u);
    CHECK(d13.exit == BossEndingExit::ToArea);
    CHECK(d13.set_sub_step);

    // boss034 Mikba Weretiger hook + spin defeat + victory fallback.
    PsxPrimEmitter em34;
    BossState c34{.prim_emitter = &em34};
    const auto* b034 = reg.Find(34u);
    CHECK(b034->has_weretiger_hook);
    CHECK(b034->has_spin_defeat);
    b034->on_init(*b034, c34);
    c34.rei_party_slot = 2u;
    b034->on_event(*b034, c34, BossEvent::RestartEnd, 0u, 0u);
    CHECK(c34.inserted_first_turn);
    CHECK(c34.HasFlag(BossFlag::MikbaFirstTurnInserted));
    b034->on_event(*b034, c34, BossEvent::ActionStart, 2u, 0u);
    CHECK(c34.forced_ability);
    CHECK(c34.forced_ability_id == kMikbaWeretiger.weretiger_ability);
    CHECK(c34.weretiger_granted);
    c34.parts[0].hp = 0;
    for (u32 i = 0u; i < 96u; ++i) {
        em34.BeginFrame();
        b034->on_tick(*b034, c34);
    }
    CHECK(c34.spin_width < kMikbaWeretiger.spin_start_width);
    CHECK(c34.spin_height == kMikbaWeretiger.spin_min_size);
    CHECK(c34.parts[0].scene_record == kMikbaWeretiger.human_form_scene_record);
    CHECK(c34.parts[0].mirror);
    BossState c34_fb{};
    b034->on_init(*b034, c34_fb);
    (void)b034->on_ending(*b034, c34_fb, BossRules::kBattleResultVictory, 0u);
    CHECK(c34_fb.weretiger_granted);
}

TEST_CASE("boss002 claws, boss012 barrier, boss024 regen, boss031 duel, and boss055 Myria phases") {
    ProgramRegistry<BossEncounter> reg;
    RegisterAllBosses(reg);

    BossState c02{};
    const auto* b002 = reg.Find(2u);
    b002->on_init(*b002, c02);
    c02.parts[0].hp = 0;
    b002->on_tick(*b002, c02);
    CHECK_FALSE(c02.parts[1].alive);

    BossState c12{};
    const auto* b012 = reg.Find(12u);
    b012->on_init(*b012, c12);
    b012->on_event(*b012, c12, BossEvent::TurnEnd, 0u, 0u);
    b012->on_tick(*b012, c12);
    CHECK(c12.HasFlag(BossFlag::AmalgamBarrier));
    CHECK(c12.parts[1].alive);
    b012->on_event(*b012, c12, BossEvent::TurnEnd, 0u, 0u);
    b012->on_tick(*b012, c12);
    CHECK_FALSE(c12.HasFlag(BossFlag::AmalgamBarrier));
    CHECK_FALSE(c12.parts[1].alive);

    BossState c24{};
    const auto* b024 = reg.Find(24u);
    b024->on_init(*b024, c24);
    for (usize i = 0u; i < c24.part_count; ++i) c24.parts[i].hp = 400;
    b024->on_tick(*b024, c24);
    CHECK(c24.HasFlag(BossFlag::StallionRegenUsed));
    CHECK(c24.parts[0].hp == 550);
    for (usize i = 0u; i < c24.part_count; ++i) c24.parts[i].hp = 300;
    b024->on_tick(*b024, c24);
    CHECK(c24.parts[0].hp == 300);

    BossState c31{};
    const auto* b031 = reg.Find(31u);
    b031->on_init(*b031, c31);
    CHECK(b031->on_ending(*b031, c31, BossRules::kBattleResultVictory, 0u).exit == BossEndingExit::ToArea);
    CHECK(b031->on_ending(*b031, c31, 0u, 0u).exit == BossEndingExit::ToArea);

    PsxPrimEmitter em55;
    BossState c55{.prim_emitter = &em55};
    const auto* b055 = reg.Find(55u);
    CHECK(b055->part_count == 4u);
    b055->on_init(*b055, c55);
    b055->on_tick(*b055, c55);
    CHECK_FALSE(c55.parts[3].alive);
    c55.parts[2].hp = 500;
    b055->on_tick(*b055, c55);
    CHECK(c55.phase_tier == 2u);
    b055->on_tick(*b055, c55);
    CHECK(c55.parts[3].alive);
    c55.parts[2].hp = 0;
    b055->on_tick(*b055, c55);
    for (usize i = 0u; i < 4u; ++i) CHECK_FALSE(c55.parts[i].alive);
    c55.parts[2].hp = 100;
    b055->on_tick(*b055, c55);
    CHECK(c55.phase_tier == 4u);
    CHECK(c55.HasFlag(BossFlag::MyriaSanctuary));
    CHECK(c55.HasFlag(BossFlag::MyriaStatusWave));
    CHECK(c55.HasFlag(BossFlag::MyriaHolocaust));
    CHECK(c55.HasFlag(BossFlag::MyriaDesperation));
}

TEST_CASE("ProgramRegistry supports live Upsert, FindMutable, Remove, and pure-data chapters/areas") {
    ProgramRegistry<BossEncounter> bosses;
    RegisterAllBosses(bosses);
    const usize base_count = bosses.Count();
    BossEncounter custom_boss{
        .boss_id = 999u, .name = "boss999", .display_name = "Custom Trial Boss", .part_count = 1u};
    CHECK(bosses.Upsert(999u, "boss999", custom_boss));
    CHECK(bosses.Find(999u)->on_init == InitBoss);
    custom_boss.display_name = "Updated Trial Boss";
    CHECK_FALSE(bosses.Upsert(999u, "boss999", custom_boss));
    CHECK(bosses.Find(999u)->display_name == "Updated Trial Boss");
    CHECK(bosses.Remove(999u));
    CHECK(bosses.Count() == base_count);

    ProgramRegistry<SpellProgram> spells;
    RegisterAllSpells(spells);
    spells.FindMutable(SpellId::Flare)->total_ticks = 42u;
    CHECK(spells.Find(SpellId::Flare)->total_ticks == 42u);

    ProgramRegistry<ScenarioProgram> scenarios;
    RegisterChildhoodScenarios(scenarios);
    REQUIRE_FALSE(scenarios.Find(Chapter::Wyndia)->beats.empty());
    ScenarioProgram ch_data{
        .scenario_id = 20u,
        .name = "scena20",
        .initial_bgm = Bgm::Wyndia,
        .initial_party = PartyPreset::AdultCore,
        .beats = {ScenarioBeatSpec{.step = 1u,
                                   .trigger_area = Area::WyndiaLower,
                                   .trigger = {12u, 14u},
                                   .completion_flag = StoryFlag::CastleEscaped,
                                   .battle = Encounter::MyriaFinal,
                                   .warp_area = Area::McNeilVillage,
                                   .warp = {8u, 8u},
                                   .advance_to = Chapter::DaunaMine}},
    };
    CHECK(scenarios.Upsert(20u, "scena20", std::move(ch_data)));
    ScenarioHost host{};
    scenarios.Find(20u)->Init(host);
    host.state.area_id = Id(Area::WyndiaLower);
    CHECK(scenarios.Find(20u)->Probe(host, 12u, 14u) == 0);
    scenarios.Find(20u)->Tick(host);
    scenarios.Find(20u)->Tick(host);
    CHECK(host.HasFlag(StoryFlag::CastleEscaped));

    ProgramRegistry<AreaProgram> areas;
    RegisterAct1AreaPrograms(areas);
    auto* village = areas.FindMutable(Area::McNeilVillage);
    village->default_rail.target_yaw = 534;
    village->features |= std::to_underlying(AreaFeatureFlags::HasCameraRails);
    AreaScriptContext ctx{.area_id = Id(Area::McNeilVillage), .player_cell_x = 10, .player_cell_y = 10};
    areas.Find(Area::McNeilVillage)->Enter(ctx);
    CHECK(ctx.camera_yaw == 534);

    AreaProgram custom_area{
        .area_id = 201u,
        .name = "area201",
        .display_name = "Custom Arena",
        .features = std::to_underlying(AreaFeatureFlags::HasCameraRails | AreaFeatureFlags::HasWallTrail),
        .default_rail = {0, 64, 0, 64, -682, 534},
    };
    CHECK(areas.Upsert(201u, "area201", custom_area));
    PsxPrimEmitter emitter;
    AreaScriptContext cctx{.area_id = 201u, .player_cell_x = 8, .player_cell_y = 9, .prim_emitter = &emitter};
    areas.Find(201u)->Tick(cctx);
    CHECK(cctx.camera_yaw == 534);
    CHECK(emitter.CellGetPalette(8u, 9u).has_value());
}

TEST_CASE("bof3_battle: RNG jitter, CommandRing atlas, and magic defense scaling") {
    sim::DeterministicRng rng(0x12345678ULL, sim::RngMode::Original);
    i8 min_j = 127;
    i8 max_j = -128;
    for (i32 i = 0; i < 512; ++i) {
        const i8 j = TurnScheduler::RollAgilityJitter(rng, sim::RngMode::Original);
        min_j = std::min(min_j, j);
        max_j = std::max(max_j, j);
    }
    CHECK(min_j == -7);
    CHECK(max_j == 8);

    CommandRing ring{};
    const CommandRingAtlas atlas = CommandRingAtlas::DefaultRetailGrid(0x99887766ULL);
    std::vector<CommandRingIconDraw> draws{};
    ring.BuildIconDraws(160.0f, 120.0f, atlas, draws);
    REQUIRE(draws.size() == kPrimaryRingSlotCount);
    for (const auto& d : draws) {
        CHECK(d.sprite.texture_id == 0x99887766ULL);
        CHECK_FALSE(d.sprite.world_space);
    }
    CHECK(draws[0].selected);
    CHECK(draws[0].label == "Attack");
    (void)ring.HandleInput(RingInput{.shoulder_right = true});
    ring.BuildIconDraws(160.0f, 120.0f, atlas, draws);
    REQUIRE(draws.size() == kTacticalRingSlotCount);
    CHECK(draws[0].label == "Formation");

    sim::DeterministicRng r1(0xB0F3u, sim::RngMode::Original);
    sim::DeterministicRng r2(0xB0F3u, sim::RngMode::Original);
    const i64 d_low = CombatResolver::RollMagicDamage(40, 20, 0, 0u, nullptr, FormationId::Normal, false, false, false,
                                                      CombatOptions{}, r1);
    const i64 d_high = CombatResolver::RollMagicDamage(40, 20, 250, 0u, nullptr, FormationId::Normal, false, false,
                                                       false, CombatOptions{}, r2);
    CHECK(d_low > d_high);
    CHECK(d_high <= (d_low / 2) + 1);
}

TEST_CASE("bof3_battle: Offensive/healing items, XP ceiling split, and Zenny/loot deposits") {
    BattleRoster roster{};
    const BattlerId ryu = SpawnBattler(roster, true, 0u, 80, 20, 18, 12, 14, 15);
    const BattlerId rei = SpawnBattler(roster, true, 1u, 0, 10, 15, 10, 20, 12);
    const BattlerId teepo = SpawnBattler(roster, true, 2u, 60, 15, 14, 9, 12, 16);
    const BattlerId goblin = SpawnBattler(roster, false, 0u, 60, 10, 10, 8, 9, 10, 1u);

    GameContent content{};
    Item molotov{};
    molotov.name = "Molotov";
    molotov.id = 42u;
    molotov.category = 0u;
    molotov.magnitude = 35u;
    molotov.elements = 1u;
    molotov.flags = kItemFlagOffensive;
    Item herb{};
    herb.name = "Herb";
    herb.id = 1u;
    herb.category = 0u;
    herb.magnitude = 40u;
    content.items.push_back(molotov);
    content.items.push_back(herb);

    party::Inventory inv{.currency = 50};
    (void)party::AddStack(inv, "item.0.42"_id, 2);
    (void)party::AddStack(inv, "item.0.1"_id, 2);
    sim::DeterministicRng rng(0x1111ULL, sim::RngMode::Original);

    const auto off_res = CombatResolver::ResolveItem(
        roster, &content, ryu, CommandChoice{.kind = ActionKind::Item, .action_id = 42u, .target = goblin},
        FormationId::Normal, CombatOptions{}, rng, &inv);
    CHECK(off_res.executed);
    CHECK(off_res.hit);
    CHECK_FALSE(off_res.healed);
    CHECK(off_res.item_consumed);
    CHECK(roster.Find(goblin)->vitals.hp < 60);
    CHECK(party::StackCount(inv, "item.0.42"_id) == 1);

    roster.Find(ryu)->vitals.hp = 30;
    const auto heal_res = CombatResolver::ResolveItem(
        roster, &content, ryu, CommandChoice{.kind = ActionKind::Item, .action_id = 1u, .target = ryu},
        FormationId::Normal, CombatOptions{}, rng, &inv);
    CHECK(heal_res.healed);
    CHECK(roster.Find(ryu)->vitals.hp == 70);

    CHECK(CombatResolver::DivideExperienceAmongSurvivors(100, 3u) == 34);
    CHECK(CombatResolver::DivideExperienceAmongSurvivors(90, 3u) == 30);
    CHECK(CombatResolver::DivideExperienceAmongSurvivors(100, 0u) == 0);

    Enemy slime{
        .name = "Eye Goo", .id = 7u, .xp = 51, .money = 120, .drop = Loot{.id = 9u, .category = 0u, .rate = 100u}};
    const std::array<BattlerId, 3> party{ryu, rei, teepo};
    CombatResolver resolver{};
    const auto rewards =
        resolver.AwardVictory(roster, std::span<const Enemy>(&slime, 1u), party, CombatOptions{}, rng, &inv);
    CHECK(rewards.survivor_count == 2u);
    CHECK(rewards.xp_per_survivor == 26);
    CHECK(roster.Find(ryu)->experience.total_exp == 26);
    CHECK(roster.Find(rei)->experience.total_exp == 0);
    CHECK(roster.Find(teepo)->experience.total_exp == 26);
    CHECK(inv.currency == 170);
    CHECK(rewards.drops_deposited == 1u);
    CHECK(party::StackCount(inv, "item.0.9"_id) == 1);
}

TEST_CASE("bof3_battle: batl_ini/sub/end loop, boss001 collapse, Act 1 spells, and source_catalog") {
    BattleRoster roster{};
    const BattlerId ryu = SpawnBattler(roster, true, 0u, 100, 20, 40, 15, 20, 12);
    const BattlerId foe = SpawnBattler(roster, false, 0u, 10, 0, 5, 2, 5, 5, 1u);
    const std::array<BattlerId, 1> allies{ryu};
    const std::array<BattlerId, 1> enemies{foe};
    TurnScheduler scheduler{};
    CombatResolver resolver{};
    sim::DeterministicRng rng(0x3333ULL, sim::RngMode::Original);

    const auto ini = BattleSetup::Initialize(roster, allies, BattleInitRequest{}, scheduler, rng);
    CHECK(ini.ready);
    CHECK(ini.archive == BattleEntry::Archive::Child);

    const std::array<std::pair<BattlerId, CommandChoice>, 1> committed{
        {{ryu, CommandChoice{.kind = ActionKind::Attack, .target = foe}}}};
    BattleRound::Begin(roster, allies, enemies, committed, TurnOrderOptions{}, scheduler, rng);
    u8 esc = 0u;
    const auto sub = BattleRound::Step({.roster = roster,
                                        .allies = allies,
                                        .enemies = enemies,
                                        .committed = committed,
                                        .formation = FormationId::Normal,
                                        .escape_attempts = esc,
                                        .is_scripted = false,
                                        .opts = CombatOptions{},
                                        .scheduler = scheduler,
                                        .resolver = resolver,
                                        .rng = rng});
    CHECK(sub.victory);

    Enemy def_foe{};
    def_foe.xp = 30;
    def_foe.money = 45;
    party::Inventory inv{};
    VictoryState end = BattleVictory::Begin(roster, std::span<const Enemy>(&def_foe, 1u), allies, CombatOptions{},
                                            resolver, rng, &inv);
    CHECK(end.rewards.total_zenny == 45);
    CHECK(inv.currency == 45);
    CHECK(BattleVictory::Advance(end, true));
    CHECK(BattleVictory::Advance(end, true));
    CHECK(BattleVictory::Advance(end, true));
    CHECK(end.finished);

    GaryMoguEncounterState gary{};
    GaryMoguBoss::Reset(gary);
    GaryMoguBoss::OnBattleEvent(gary, BossEvent::BattleReset, 0u, 0u, false, 0u);
    CHECK(gary.ryu_dragon_form);
    GaryMoguBoss::OnBattleEvent(gary, BossEvent::ActionStart, 0u, kGaryMogu.whelp_breath_ability, false, 0u);
    CHECK(gary.gary_hp == 1);
    CHECK(gary.mogu_hp == 1);
    spells::PsxPrimEmitter emitter{};
    GaryMoguBoss::StepGaryCollapse(gary, 12, &emitter);
    GaryMoguBoss::StepMoguCollapse(gary, 12);
    for (u16 i = 0u; i < kGaryMogu.mogu_char_timer; ++i) GaryMoguBoss::StepMoguCollapse(gary, 12);
    CHECK(gary.mogu.charred);
    GaryMoguBoss::StepGaryCollapse(gary, 12, &emitter);
    CHECK(gary.gary.charred);
    CHECK(emitter.Size() == 2u);

    const auto act1_spells = ChildhoodSpells::AllSpells();
    CHECK(act1_spells.size() == 14u);
    for (const ChildhoodSpellDesc& sp : act1_spells) {
        ChildhoodSpellState st{};
        ChildhoodSpells::Begin(st, sp.magic_id, 80, 120, 220, 110);
        spells::PsxPrimEmitter sp_emitter{};
        bool impacted = false;
        while (!st.finished) impacted = ChildhoodSpells::StepTick(st, sp_emitter) || impacted;
        CHECK(impacted);
        CHECK(sp_emitter.Size() > 0u);
    }

    CHECK(bof3::AllSourceRefs().size() >= 80u);
    CHECK(bof3::FindSourceByID("dauna_mine")->old_module == "SCENA00");
    CHECK(bof3::FindSourceByModule("BOSS034")->retail_id == 34u);
    CHECK(bof3::FindSourceByOldSymbol("Party_GetWalkType")->old_module == "SLUS_004.22");
    CHECK(bof3::FindSourceByRetailIndex("area", 24u)->old_module == "AREA024");
    CHECK_FALSE(bof3::SearchSourceRefs("BOSS034").empty());
}

TEST_CASE("bof3_battle: Enemy AI reactions, Sleep-wake, Might/Purify, and unbounded BattleRoster sync") {
    const GameContent content = MakeStatusSpellContent();
    BattleRoster roster{};
    const BattlerId peco = SpawnBattler(roster, true, 0u, 200, 40, 30, 20, 12, 25, 0u, 6u, 10);
    roster.Find(peco)->vitals.hp = 100;
    const BattlerId foe = SpawnBattler(roster, false, 0u, 120, 20, 16, 10, 10, 12, 50u, 0u, 8);
    roster.Find(foe)->vitals.hp = 40;

    Enemy foe_def{.name = "MageGoblin", .id = 50u, .hp = 120, .ap = 20u, .skills = {91u}};
    foe_def.tactics.skills = {0u, 0u, 0u, 0u};
    Tactics low_hp_rx{};
    low_hp_rx.condition = 1u;
    low_hp_rx.value = 50u;
    low_hp_rx.pattern = 0x00u;
    low_hp_rx.skills = {91u, 91u, 91u, 91u};
    foe_def.reactions.push_back(low_hp_rx);

    const std::array<BattlerId, 1> allies{peco};
    const std::array<BattlerId, 1> enemies{foe};
    const std::array<Enemy, 1> enemy_defs{foe_def};
    CombatResolver resolver{};
    CombatOptions opts{};
    sim::DeterministicRng rng{0x12345678ULL, sim::RngMode::Original};

    bool slept = false;
    for (i32 i = 0; i < 16 && !slept; ++i) {
        slept = CombatResolver::ResolveMagic(
                    roster, &content, peco,
                    CommandChoice{.kind = ActionKind::Ability, .action_id = kAbilitySleep, .target = foe}, allies,
                    enemies, FormationId::Normal, opts, rng)
                    .status_applied;
    }
    REQUIRE(slept);
    CHECK((roster.Find(foe)->ailments.mask & kBattleStatusSleeping) != 0u);
    CHECK((roster.Find(foe)->ailments.mask & kBattleStatusPoisoned) == 0u);
    CHECK(resolver.ResolveAttack(roster, peco, foe, allies, FormationId::Normal, opts, rng).hit);
    CHECK((roster.Find(foe)->ailments.mask & kBattleStatusSleeping) == 0u);

    const i64 pwr_before = roster.Find(peco)->stats.power;
    CHECK(CombatResolver::ResolveMagic(
              roster, &content, peco,
              CommandChoice{.kind = ActionKind::Ability, .action_id = kAbilityMight, .target = peco}, allies, enemies,
              FormationId::Normal, opts, rng)
              .buff_applied);
    CHECK(roster.Find(peco)->stats.power > pwr_before);

    roster.Find(peco)->ailments.mask = kBattleStatusPoisoned | kBattleStatusBlind;
    (void)CombatResolver::ResolveMagic(
        roster, &content, peco, CommandChoice{.kind = ActionKind::Ability, .action_id = kAbilityPurify, .target = peco},
        allies, enemies, FormationId::Normal, opts, rng);
    CHECK(roster.Find(peco)->ailments.mask == 0u);

    TurnScheduler scheduler{};
    scheduler.Reset(false, false);
    const std::array<std::pair<BattlerId, CommandChoice>, 1> committed{
        {{peco, CommandChoice{.kind = ActionKind::Defend, .target = peco}}}};
    BattleRound::Begin(roster, allies, enemies, committed, {}, scheduler, rng);
    u8 esc = 0u;
    bool cast_flare = false;
    bool round_ended = false;
    for (i32 step = 0; step < 8 && !round_ended; ++step) {
        const auto out = BattleRound::Step({.roster = roster,
                                            .content = &content,
                                            .allies = allies,
                                            .enemies = enemies,
                                            .committed = committed,
                                            .formation = FormationId::Normal,
                                            .escape_attempts = esc,
                                            .is_scripted = false,
                                            .opts = opts,
                                            .scheduler = scheduler,
                                            .resolver = resolver,
                                            .rng = rng,
                                            .enemy_defs = enemy_defs});
        cast_flare = cast_flare ||
                     (out.acted_actor == foe && out.acted_kind == ActionKind::Ability && out.acted_ability_id == 91u);
        round_ended = out.round_finished;
    }
    CHECK(cast_flare);
    CHECK(round_ended);
}

TEST_CASE("bof3_battle: Unbounded BattleRoster syncs 5 allies & 10 enemies without retail caps") {
    party::PartyRoster party_roster{};
    for (u32 i = 0u; i < 5u; ++i) {
        party::Character ch{};
        ch.identity.character_id = i;
        ch.base.max_hp = 120 + static_cast<i64>(i) * 10;
        ch.base.max_ap = 30;
        ch.vitals = party::Vitals{.hp = ch.base.max_hp, .ap = 30};
        REQUIRE(party_roster.AddMember(party_roster.CreateCharacter(std::move(ch)), true));
    }
    BattleRoster big_roster{};
    const auto synced = big_roster.SyncFromParty(party_roster);
    REQUIRE(synced.size() == 5u);
    CHECK(big_roster.LivingAllies().size() == 5u);
    for (u32 i = 0u; i < 10u; ++i) {
        (void)SpawnBattler(big_roster, false, static_cast<u8>(i), 50, 10, 10, 5, 8, 5, i + 1u);
    }
    CHECK(big_roster.LivingEnemies().size() == 10u);
    big_roster.Find(synced[0])->vitals.hp = 42;
    big_roster.Find(synced[0])->ailments.mask = kBattleStatusPoisoned;
    big_roster.SyncBackToParty(party_roster);
    CHECK(party_roster.Find(party_roster.active_members[0])->vitals.hp == 42);
    CHECK(party_roster.Find(party_roster.active_members[0])->ailments.mask == kBattleStatusPoisoned);
}

TEST_CASE("bof3_battle: AoE heal/buff targets allies, items require inventory, sleeping/paralyzed foes never counter") {
    BattleRoster roster{};
    const BattlerId ryu = SpawnBattler(roster, true, 0u, 100, 30, 30, 15, 15, 25, 0u);
    const BattlerId nina = SpawnBattler(roster, true, 1u, 100, 30, 20, 12, 14, 30, 1u);
    const BattlerId foe = SpawnBattler(roster, false, 0u, 100, 20, 25, 10, 10, 10, 1u);
    roster.Find(ryu)->vitals.hp = 40;
    roster.Find(nina)->vitals.hp = 40;
    roster.Find(foe)->vitals.hp = 50;

    GameContent content{};
    Ability heal_ab{};
    heal_ab.name = "Heal All";
    heal_ab.id = kAbilityHeal;
    heal_ab.cost = 4u;
    heal_ab.power = 30u;
    heal_ab.flags = 1u;
    content.abilities.push_back(std::move(heal_ab));

    Ability prot_ab{};
    prot_ab.name = "Protect All";
    prot_ab.id = kAbilityProtect;
    prot_ab.cost = 4u;
    content.abilities.push_back(std::move(prot_ab));

    Item herb{};
    herb.name = "Herb";
    herb.id = 1u;
    herb.category = 0u;
    herb.magnitude = 40u;
    content.items.push_back(std::move(herb));

    const std::array<BattlerId, 2> allies{ryu, nina};
    const std::array<BattlerId, 1> enemies{foe};
    sim::DeterministicRng rng(0x5555ULL, sim::RngMode::Original);

    // 1. AoE Heal heals allies and leaves enemy HP untouched.
    const auto heal_out = CombatResolver::ResolveMagic(
        roster, &content, nina,
        CommandChoice{.kind = ActionKind::Ability, .action_id = kAbilityHeal, .target_all = true}, allies, enemies,
        FormationId::Normal, CombatOptions{}, rng);
    CHECK(heal_out.healed);
    CHECK(roster.Find(ryu)->vitals.hp > 40);
    CHECK(roster.Find(nina)->vitals.hp > 40);
    CHECK(roster.Find(foe)->vitals.hp == 50);

    // 2. AoE Buff buffs allies and does not buff enemy defense.
    const i64 ryu_def_before = roster.Find(ryu)->stats.defense;
    const i64 foe_def_before = roster.Find(foe)->stats.defense;
    const auto buff_out = CombatResolver::ResolveMagic(
        roster, &content, nina,
        CommandChoice{.kind = ActionKind::Ability, .action_id = kAbilityProtect, .target_all = true}, allies, enemies,
        FormationId::Normal, CombatOptions{}, rng);
    CHECK(buff_out.buff_applied);
    CHECK(roster.Find(ryu)->stats.defense > ryu_def_before);
    CHECK(roster.Find(foe)->stats.defense == foe_def_before);

    // 3. Battle item with empty inventory (or null inventory) refuses to execute (no infinite free items).
    party::Inventory empty_inv{};
    roster.Find(ryu)->vitals.hp = 25;
    const auto no_stock = CombatResolver::ResolveItem(
        roster, &content, ryu, CommandChoice{.kind = ActionKind::Item, .action_id = 1u, .target = ryu},
        FormationId::Normal, CombatOptions{}, rng, &empty_inv);
    CHECK_FALSE(no_stock.executed);
    CHECK_FALSE(no_stock.item_consumed);
    CHECK(roster.Find(ryu)->vitals.hp == 25);

    const auto null_inv = CombatResolver::ResolveItem(
        roster, &content, ryu, CommandChoice{.kind = ActionKind::Item, .action_id = 1u, .target = ryu},
        FormationId::Normal, CombatOptions{}, rng, nullptr);
    CHECK_FALSE(null_inv.executed);
    CHECK(roster.Find(ryu)->vitals.hp == 25);

    // 4. Sleeping and paralyzed enemies with 100% counter never counter physical attacks.
    CombatResolver resolver{};
    roster.Find(foe)->flags.can_counter = true;
    roster.Find(foe)->flags.reprisal_pct = 100u;

    roster.Find(foe)->vitals.hp = 100;
    roster.Find(foe)->ailments.mask = kBattleStatusSleeping;
    const auto sleep_atk = resolver.ResolveAttack(roster, ryu, foe, allies, FormationId::Normal, CombatOptions{}, rng);
    CHECK(sleep_atk.hit);
    CHECK_FALSE(sleep_atk.countered);

    roster.Find(foe)->vitals.hp = 100;
    roster.Find(foe)->ailments.mask = kBattleStatusParalyzed;
    const auto para_atk = resolver.ResolveAttack(roster, ryu, foe, allies, FormationId::Normal, CombatOptions{}, rng);
    CHECK(para_atk.hit);
    CHECK_FALSE(para_atk.countered);
}

TEST_CASE("ProgramRegistry program entries own their names after temporary source strings expire") {
    ProgramRegistry<ScenarioProgram> scenarios;
    ProgramRegistry<AreaProgram> areas;
    ProgramRegistry<spells::SpellProgram> spells_reg;
    ProgramRegistry<boss::BossEncounter> bosses;
    ProgramRegistry<FieldPartyPreset> presets;

    {
        Str tmp_name = "dynamic_mod_entry_name_beyond_sso_capacity_1234567890";
        Str tmp_disp = "Dynamic Mod Display Name Beyond SSO Capacity 0987654321";
        scenarios.Upsert(900u, tmp_name, ScenarioProgram{.scenario_id = 900u, .name = tmp_name});
        areas.Upsert(900u, tmp_name, AreaProgram{.area_id = 900u, .name = tmp_name, .display_name = tmp_disp});
        spells_reg.Upsert(900u, tmp_name, spells::SpellProgram{.magic_id = 900u, .name = tmp_name});
        bosses.Upsert(900u, tmp_name, boss::BossEncounter{.boss_id = 900u, .name = tmp_name, .display_name = tmp_disp});
        presets.Upsert(900u, tmp_name, FieldPartyPreset{.id = 900u, .name = tmp_name});
        tmp_name.assign(tmp_name.size(), 'X');
        tmp_disp.assign(tmp_disp.size(), 'Y');
    }

    CHECK(scenarios.Find(900u)->name == "dynamic_mod_entry_name_beyond_sso_capacity_1234567890");
    CHECK(areas.Find(900u)->display_name == "Dynamic Mod Display Name Beyond SSO Capacity 0987654321");
    CHECK(spells_reg.Find(900u)->name == "dynamic_mod_entry_name_beyond_sso_capacity_1234567890");
    CHECK(bosses.Find(900u)->display_name == "Dynamic Mod Display Name Beyond SSO Capacity 0987654321");
    CHECK(presets.Find(900u)->name == "dynamic_mod_entry_name_beyond_sso_capacity_1234567890");
}

TEST_CASE("Table chapters execute runtime-edited ScenarioProgram::beats and expose script_hook_id/userdata") {
    ProgramRegistry<ScenarioProgram> reg;
    RegisterChildhoodScenarios(reg);
    auto* s2 = reg.FindMutable(Chapter::McNeilManor);
    REQUIRE(s2 != nullptr);
    REQUIRE(s2->beats.size() >= 4u);

    // Move beat 0's trigger cell and append a brand new mod beat at runtime.
    s2->beats[0].trigger = Cell{11u, 22u};
    s2->beats[0].script_hook_id = "mod.beat.manor_entry"_id;
    s2->beats.push_back(ScenarioBeatSpec{
        .step = 9u,
        .trigger_area = Area::McNeilVillage,
        .trigger = {7u, 8u},
        .completion_flag = StoryFlag::HideSeekCleared,
        .warp_area = Area::WyndiaLower,
        .warp = {3u, 4u},
        .script_hook_id = "mod.beat.bonus_warp"_id,
    });
    u32 hook_cookie = 42u;
    s2->script_hook_id = "mod.scenario.scena02"_id;
    s2->userdata = &hook_cookie;

    ScenarioHost host{};
    s2->Init(host);
    CHECK(host.program == s2);
    CHECK(host.program->script_hook_id == "mod.scenario.scena02"_id);
    CHECK(host.program->userdata == &hook_cookie);

    // Old frozen coordinate no longer triggers; edited coordinate triggers beat 0.
    host.state.area_id = Id(Area::McNeilManorArea);
    CHECK(s2->Probe(host, 54u, 82u) == -1);
    CHECK(s2->Probe(host, 11u, 22u) == 0);
    s2->Tick(host);
    s2->Tick(host);
    CHECK(host.HasFlag(StoryFlag::ManorApproach));

    // Appended runtime beat triggers and executes cleanly.
    const i32 bonus_idx = static_cast<i32>(s2->beats.size() - 1u);
    host.state.area_id = Id(Area::McNeilVillage);
    CHECK(s2->Probe(host, 7u, 8u) == bonus_idx);
    s2->Tick(host);
    CHECK(host.HasFlag(StoryFlag::HideSeekCleared));
    CHECK(HasWarp(host, Area::WyndiaLower));

    // AreaProgram, BossEncounter, and SpellProgram also preserve optional script_hook_id and userdata.
    AreaProgram area_prog{
        .area_id = 500u, .name = "mod_area", .script_hook_id = "mod.area.hook"_id, .userdata = &hook_cookie};
    AreaScriptContext actx{};
    area_prog.Enter(actx);
    REQUIRE(actx.program == &area_prog);
    CHECK(actx.program->script_hook_id == "mod.area.hook"_id);
    CHECK(actx.program->userdata == &hook_cookie);

    boss::BossEncounter boss_prog{
        .boss_id = 500u, .name = "mod_boss", .script_hook_id = "mod.boss.hook"_id, .userdata = &hook_cookie};
    CHECK(boss_prog.script_hook_id == "mod.boss.hook"_id);
    CHECK(boss_prog.userdata == &hook_cookie);

    spells::SpellProgram spell_prog{
        .magic_id = 500u, .name = "mod_spell", .script_hook_id = "mod.spell.hook"_id, .userdata = &hook_cookie};
    CHECK(spell_prog.script_hook_id == "mod.spell.hook"_id);
    CHECK(spell_prog.userdata == &hook_cookie);
}

TEST_CASE("story_bosses_and_spells: HydrateFromCatalog overrides retail entries, registers customs, keeps defaults") {
    ProgramRegistry<BossEncounter> bosses{};
    RegisterAllBosses(bosses);
    ProgramRegistry<SpellProgram> spells{};
    RegisterAllSpells(spells);

    sim::PrototypeDb db{};
    bof3::core::StableIdRegistry ids{};
    SeedBossPrototypes(bosses, db, &ids);
    SeedSpellPrototypes(spells, db, &ids);

    // Patch retail boss001 (Gary & Mogu) and add a custom mod boss.
    sim::PrototypeRecord boss_patch{};
    boss_patch.strings["display_name"] = "Empowered Gary & Mogu";
    boss_patch.flags["has_retreat_hp"] = true;
    REQUIRE(db.Patch("boss", "boss001", boss_patch, "test_mod"));

    sim::PrototypeRecord custom_boss{};
    custom_boss.category = "boss";
    custom_boss.id = "test_mod:solar_wyrm";
    custom_boss.strings["display_name"] = "Solar Wyrm";
    custom_boss.numbers["part_count"] = 2.0;
    custom_boss.strings["part_0_name"] = "Wyrm Core";
    custom_boss.strings["part_1_name"] = "Wyrm Wings";
    db.Upsert(custom_boss, "test_mod");

    // Patch retail magic001 and add a custom mod spell via "ability".
    sim::PrototypeRecord spell_patch{};
    spell_patch.numbers["total_ticks"] = 44.0;
    spell_patch.numbers["impact_tick"] = 20.0;
    spell_patch.numbers["tint_r"] = 120.0;
    REQUIRE(db.Patch("spell", "magic001", spell_patch, "test_mod"));

    sim::PrototypeRecord custom_spell{};
    custom_spell.category = "ability";
    custom_spell.id = "test_mod:nova_burst";
    custom_spell.strings["name"] = "Nova Burst";
    custom_spell.numbers["total_ticks"] = 40.0;
    custom_spell.numbers["impact_tick"] = 18.0;
    db.Upsert(custom_spell, "test_mod");

    ids.RegisterFromCatalog(db);
    db.Freeze();

    HydrateFromCatalog(bosses, db, &ids);
    HydrateFromCatalog(spells, db, &ids);

    const auto* gary = bosses.Find(1u);
    REQUIRE(gary != nullptr);
    CHECK(gary->display_name == "Empowered Gary & Mogu");
    CHECK(gary->has_retreat_hp);
    CHECK(gary->has_floor_charring); // Unmodified retail default preserved.

    const auto* nue = bosses.Find(2u);
    REQUIRE(nue != nullptr);
    CHECK(nue->display_name == "Nue"); // Untouched retail boss stays default.

    const u32 wyrm_id = ids.FindNumericId("boss", "test_mod:solar_wyrm").value();
    const auto* wyrm = bosses.Find(wyrm_id);
    REQUIRE(wyrm != nullptr);
    CHECK(wyrm->display_name == "Solar Wyrm");
    CHECK(wyrm->part_count == 2u);
    CHECK(wyrm->parts[1].name == "Wyrm Wings");

    const auto* flare = spells.Find(1u);
    REQUIRE(flare != nullptr);
    CHECK(flare->total_ticks == 44u);
    CHECK(flare->impact_tick == 20u);
    CHECK(flare->tint_r == 120u);
    CHECK(flare->has_palette_fade); // Unmodified retail default preserved.

    const u32 nova_id = ids.FindNumericId("ability", "test_mod:nova_burst").value();
    const auto* nova = spells.Find(nova_id);
    REQUIRE(nova != nullptr);
    CHECK(nova->name == "Nova Burst");
    CHECK(nova->total_ticks == 40u);
    CHECK(nova->impact_tick == 18u);
}

} // namespace
