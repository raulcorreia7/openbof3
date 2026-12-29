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

constexpr std::array<u32, kBossCount> kExpectedBossIds{{
    1u,  2u,  4u,  7u,  8u,  12u, 13u, 14u, 15u, 17u, 18u, 21u, 22u, 23u, 24u, 25u, 28u, 29u,
    30u, 31u, 32u, 33u, 34u, 35u, 36u, 37u, 38u, 40u, 42u, 49u, 50u, 51u, 52u, 54u, 55u,
}};

bool HasAction(const ScenarioHost& host, ScenarioAction::Kind kind, u32 param_a = 0u, bool check_param = false) {
    return std::ranges::any_of(host.actions, [&](const ScenarioAction& a) {
        return a.kind == kind && (!check_param || a.param_a == param_a);
    });
}

bool HasWarp(const ScenarioHost& host, Area area) {
    return std::ranges::any_of(host.actions, [area](const ScenarioAction& a) {
        return a.kind == ScenarioAction::Kind::WarpArea && a.area_id == Id(area);
    });
}

void RunBeat(const ScenarioProgram& prog, ScenarioHost& host, Area area, u16 x, u16 y, i32 probe, u32 frames) {
    host.state.area_id = Id(area);
    CHECK(prog.Probe(host, x, y) == probe);
    for (u32 i = 0u; i < frames; ++i) prog.Tick(host);
}

BattlerId SpawnBattler(BattleRoster& roster, bool is_ally, u8 slot, i64 hp, i64 ap, i64 pwr, i64 def, i64 agi,
                       i64 intel, u32 enemy_id = 0u, u32 char_id = 0u, i64 lvl = 5) {
    BattleActor actor{};
    actor.identity.character_id = char_id;
    actor.combatant = Combatant{.slot = slot, .enemy_id = enemy_id, .is_ally = is_ally};
    actor.vitals = party::Vitals{.hp = hp, .ap = ap};
    actor.base = {.level = lvl,
                  .max_hp = hp,
                  .max_ap = ap,
                  .power = pwr,
                  .defense = def,
                  .agility = agi,
                  .intelligence = intel,
                  .crit_rate = 6.0,
                  .evasion = 0.0,
                  .accuracy = 100.0};
    actor.stats = {.level = lvl,
                   .max_hp = hp,
                   .max_ap = ap,
                   .power = pwr,
                   .defense = def,
                   .agility = agi,
                   .intelligence = intel,
                   .crit_rate = 6.0,
                   .evasion = 0.0,
                   .accuracy = 100.0};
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
    PsxPrimEmitter em_a;
    PsxPrimEmitter em_b;
    BossState ctx_a{.prim_emitter = &em_a};
    BossState ctx_b{.prim_emitter = &em_b};
    prog.on_init(prog, ctx_a);
    CHECK(ctx_a.part_count == prog.part_count);

    em_a.BeginFrame();
    prog.on_tick(prog, ctx_a);
    CHECK(ctx_a.phase_tier == 1u);
    const usize prims_p1 = em_a.PrimitiveCount();
    CHECK(prims_p1 > 0u);

    auto set_hp = [&](i32 hp) {
        for (usize i = 0u; i < ctx_a.part_count; ++i)
            if (prog.parts[i].targetable) ctx_a.parts[i].hp = hp;
        em_a.BeginFrame();
        prog.on_tick(prog, ctx_a);
    };
    set_hp(500);
    CHECK(ctx_a.phase_tier == 2u);
    set_hp(200);
    CHECK(ctx_a.phase_tier == 3u);
    if (prog.has_retreat_hp) CHECK(ctx_a.retreat_triggered);

    CHECK(prog.on_ending(prog, ctx_a, BossRules::kBattleResultVictory, 0u).exit != BossEndingExit::None);
    CHECK(prog.on_ending(prog, ctx_a, 0u, 0u).exit != BossEndingExit::None);

    prog.on_init(prog, ctx_b);
    em_b.BeginFrame();
    prog.on_tick(prog, ctx_b);
    CHECK(em_b.PrimitiveCount() == prims_p1);
    CHECK(ctx_b.phase_tier == 1u);
}

GameContent MakeStatusSpellContent() {
    GameContent content{};
    content.abilities = {
        Ability{.name = "Sleep",
                .id = kAbilitySleep,
                .cost = 2u,
                .power = 0u,
                .elements = 0u,
                .type = 0u,
                .flags = 1u << 2u,
                .ability_flags = 0u},
        Ability{.name = "Purify",
                .id = kAbilityPurify,
                .cost = 2u,
                .power = 0u,
                .elements = 0u,
                .type = 1u,
                .flags = 0u,
                .ability_flags = 0u},
        Ability{.name = "Might",
                .id = kAbilityMight,
                .cost = 2u,
                .power = 0u,
                .elements = 0u,
                .type = 1u,
                .flags = 0u,
                .ability_flags = 0u},
        Ability{.name = "Flare",
                .id = 91u,
                .cost = 3u,
                .power = 18u,
                .elements = 1u,
                .type = 2u,
                .flags = 0u,
                .ability_flags = 0u},
    };
    return content;
}

TEST_CASE("Childhood scenarios SCENA02..07 register and drive Act 2 beats") {
    ProgramRegistry<ScenarioProgram> reg;
    RegisterAct1ScenarioPrograms(reg);
    RegisterChildhoodScenarios(reg);
    CHECK(reg.Count() == 2u + kChildhoodScenarioCount);
    for (u32 id = Id(Chapter::McNeilManor); id <= Id(Chapter::AngelTower); ++id) {
        const auto* prog = reg.Find(id);
        REQUIRE(prog != nullptr);
        CHECK(prog->scenario_id == id);
        CHECK_FALSE(prog->beats.empty());
        CHECK(prog->on_init == nullptr);
        CHECK(prog->on_frame == nullptr);
        CHECK(prog->probe_position == nullptr);
        CHECK(prog->dispatch_state == nullptr);
        CHECK(reg.FindByName(std::format("scena{:02}", id)) == prog);
    }

    PsxPrimEmitter emitter;
    ScenarioHost host{.prim_emitter = &emitter};

    // SCENA02: includes battle_busy gating on Amalgam.
    const auto* s2 = reg.Find(Chapter::McNeilManor);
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
    CHECK(emitter.CellGetPalette(27u, 20u).value_or(0u) == 0x0Cu);
    CHECK(HasAction(host, ScenarioAction::Kind::ShakeCamera));
    CHECK(HasWarp(host, Area::CedarWoodsBunyan));
    RunBeat(*s2, host, Area::CedarWoodsBunyan, 50u, 18u, 3, 2u);
    CHECK(host.HasFlag(StoryFlag::BunyanRecovered));
    CHECK(HasAction(host, ScenarioAction::Kind::AdvanceScenario, Id(Chapter::Wyndia), true));

    // SCENA03..07 table-driven verification.
    struct ChildhoodBeat {
        Chapter chapter;
        bool init;
        Area area;
        u16 x, y;
        i32 probe;
        u32 frames;
        StoryFlag flag;
        u16 fx_pal;
        Area warp;
        Chapter advance;
    };
    constexpr std::array<ChildhoodBeat, 14> kBeats{{
        {Chapter::Wyndia, true, Area::WyndiaCastleBasement, 35u, 45u, 0, 2u, StoryFlag::CastleEscaped, 0u, Area::None,
         Chapter::None},
        {Chapter::Wyndia, false, Area::WyndianCatacombs, 16u, 24u, 2, 2u, StoryFlag::CatacombsCleared, 0x14u,
         Area::WyndiaBasementTeleporter, Chapter::None},
        {Chapter::Wyndia, false, Area::MountBoumoreFirst, 28u, 22u, 3, 2u, StoryFlag::BoumoreCrossed, 0u, Area::None,
         Chapter::MomoTower},
        {Chapter::MomoTower, true, Area::MomoTowerFirstFloor, 42u, 33u, 0, 2u, StoryFlag::TowerEntered, 0x18u,
         Area::None, Chapter::None},
        {Chapter::MomoTower, false, Area::MomoTowerTop, 20u, 14u, 1, 1u, StoryFlag::RocketLaunched, 0u,
         Area::RocketLanding, Chapter::None},
        {Chapter::MomoTower, false, Area::Dump, 34u, 28u, 2, 2u, StoryFlag::MutantDefeated, 0u, Area::Plant,
         Chapter::None},
        {Chapter::MomoTower, false, Area::Plant, 68u, 33u, 3, 2u, StoryFlag::PecoBorn, 0u, Area::None,
         Chapter::Contest},
        {Chapter::Contest, true, Area::ContestEmitaiFight, 53u, 7u, 1, 2u, StoryFlag::EmitaiDefeated, 0u, Area::None,
         Chapter::None},
        {Chapter::Contest, false, Area::ContestGarrFight, 40u, 20u, 2, 2u, StoryFlag::GarrJoined, 0u,
         Area::MaekyssGorge, Chapter::None},
        {Chapter::Contest, false, Area::MaekyssGorge, 29u, 52u, 3, 2u, StoryFlag::StallionDefeated, 0u, Area::None,
         Chapter::Rhapala},
        {Chapter::Rhapala, true, Area::LighthouseInside, 22u, 18u, 1, 2u, StoryFlag::BeaconLit, 0x1Cu, Area::None,
         Chapter::None},
        {Chapter::Rhapala, false, Area::MountZubloGisshan, 16u, 32u, 3, 2u, StoryFlag::ZubloCleared, 0u, Area::None,
         Chapter::AngelTower},
        {Chapter::AngelTower, true, Area::AngelTowerLower, 30u, 24u, 2, 2u, StoryFlag::TowerDoorOpened, 0x20u,
         Area::None, Chapter::None},
        {Chapter::AngelTower, false, Area::AngelTowerGarrFight, 37u, 28u, 3, 2u, StoryFlag::ChildhoodComplete, 0u,
         Area::DaunaMineGarr, Chapter::AdultTimeskip},
    }};
    for (const auto& b : kBeats) {
        const auto* prog = reg.Find(b.chapter);
        REQUIRE(prog != nullptr);
        if (b.init) prog->Init(host);
        RunBeat(*prog, host, b.area, b.x, b.y, b.probe, b.frames);
        CHECK(host.HasFlag(b.flag));
        if (b.fx_pal != 0u) CHECK(emitter.CellGetPalette(b.x, b.y).value_or(0u) == b.fx_pal);
        if (b.warp != Area::None) CHECK(HasWarp(host, b.warp));
        if (b.advance != Chapter::None)
            CHECK(HasAction(host, ScenarioAction::Kind::AdvanceScenario, Id(b.advance), true));
    }
    CHECK(HasAction(host, ScenarioAction::Kind::StartXa, 2u, true));
}

TEST_CASE("Childhood and Adult areas register and execute shared FX, fishing, and wall trail") {
    ProgramRegistry<AreaProgram> child_reg;
    ProgramRegistry<AreaProgram> adult_reg;
    RegisterAct1AreaPrograms(child_reg);
    RegisterChildhoodAreas(child_reg);
    RegisterAdultAreas(adult_reg);
    CHECK(child_reg.Count() == kAct1AreaCount + kChildhoodAreaCount);
    CHECK(adult_reg.Count() == kAdultAreaCount);

    PsxPrimEmitter emitter;
    for (const u32 id : {kChildhoodAreaMinId, Id(Area::MomoTowerFirstFloor), kChildhoodAreaMaxId}) {
        const auto* prog = child_reg.Find(id);
        REQUIRE(prog != nullptr);
        CHECK_FALSE(prog->display_name.empty());
        CHECK(child_reg.FindByName(std::format("area{:03}", id)) == prog);
        AreaScriptContext ctx{.area_id = id, .player_cell_x = 12, .player_cell_y = 14, .prim_emitter = &emitter};
        prog->on_enter(ctx);
        prog->on_tick(ctx);
        CHECK_FALSE(ctx.triggered_events.empty());
    }

    AreaScriptContext fx{.prim_emitter = &emitter};
    const std::array<std::tuple<u32, u16, u16, u16>, 5> fx_cases{{
        {Id(Area::MomoTowerFirstFloor), 42u, 33u, 0x14u},
        {Id(Area::LighthouseInside), 22u, 18u, 0x1Cu},
        {Id(Area::AngelTowerLower), 30u, 24u, 0x20u},
        {Id(Area::MountZubloGisshan), 16u, 32u, 0x24u},
        {Id(Area::TidalCavesInner), 24u, 18u, 0x28u},
    }};
    for (const auto& [area_id, cx, cy, pal] : fx_cases) {
        fx.area_id = area_id;
        (void)child_reg.Find(area_id)->on_area_script(fx, 1u);
        CHECK(emitter.CellGetPalette(cx, cy).value_or(0u) == pal);
    }

    fx.area_id = 89u;
    fx.triggered_events.clear();
    child_reg.Find(89u)->on_tick(fx);
    REQUIRE_FALSE(fx.triggered_events.empty());
    CHECK((fx.triggered_events.back() & 0xF000u) == 0x2000u);

    fx.area_id = Id(Area::ContestGarrFight);
    fx.player_cell_x = 10;
    fx.player_cell_y = 12;
    child_reg.Find(fx.area_id)->on_tick(fx);
    CHECK(emitter.CellGetPalette(10u, 12u).has_value());

    for (const u32 id : {kAdultAreaMinId, Id(Area::ParchShisu), Id(Area::DesertOfDeath), kAdultAreaMaxId}) {
        const auto* area = adult_reg.Find(id);
        REQUIRE(area != nullptr);
        CHECK(adult_reg.FindByName(std::format("area{:03}", id)) == area);
        CHECK_FALSE(area->display_name.empty());
        AreaScriptContext ctx{.area_id = id, .prim_emitter = &emitter};
        area->on_enter(ctx);
        area->on_tick(ctx);
        (void)area->on_area_script(ctx, 1u);
        CHECK(ctx.frame_count == 1u);
        CHECK_FALSE(ctx.triggered_events.empty());
    }
    const std::array<std::pair<Area, StrView>, 7> names{{
        {Area::ParchShisu, "Parch"},
        {Area::ContainerYard, "Container Yard"},
        {Area::CaerXhanLift, "Caer Xhan Lift Area"},
        {Area::MyriaStationRoom, "Myria Station Myria Room"},
        {Area::DesertOfDeath, "Desert of Death Map"},
        {Area::EndGameSave, "End Game Save"},
        {Area::EndGameEpilogue, "End Game Epilogue"},
    }};
    for (const auto& [a, expected] : names) CHECK(adult_reg.Find(a)->display_name == expected);
}

TEST_CASE("Adult campaign SCENA08..SCENA19 covers timeskip through endings, credits, Clear Save, and NG+") {
    ProgramRegistry<ScenarioProgram> reg;
    RegisterAdultScenarios(reg);
    CHECK(reg.Count() == kAdultScenarioCount);
    for (u32 id = Id(Chapter::AdultTimeskip); id <= Id(Chapter::NewGamePlus); ++id) {
        const auto* prog = reg.Find(id);
        REQUIRE(prog != nullptr);
        CHECK(reg.FindByName(std::format("scena{:02}", id)) == prog);
        PsxPrimEmitter em;
        ScenarioHost h{.prim_emitter = &em};
        prog->on_init(h);
        CHECK(h.state.scenario_id == static_cast<u8>(id));
        CHECK_FALSE(h.actions.empty());
        prog->on_frame(h);
        CHECK(h.state.frame_count == 1u);
    }

    PsxPrimEmitter emitter;
    ScenarioHost host{.prim_emitter = &emitter};
    struct AdultBeat {
        Chapter ch;
        bool init;
        Area area;
        u16 x, y;
        i32 probe;
        u32 frames;
        StoryFlag flag;
    };
    constexpr std::array<AdultBeat, 14> kAdultBeats{{
        {Chapter::AdultTimeskip, true, Area::DaunaMineAdult, 51u, 39u, 0, 2u, StoryFlag::AdultZombieDragonCleared},
        {Chapter::AdultTimeskip, false, Area::OgreRoad, 47u, 31u, 1, 2u, StoryFlag::AdultReiReunited},
        {Chapter::AdultTimeskip, false, Area::GarrTemple, 28u, 3u, 2, 1u, StoryFlag::AdultGarrTempleCleared},
        {Chapter::HiddenFactory, true, Area::HiddenFactorySlug, 18u, 14u, 0, 2u, StoryFlag::HiddenFactoryCleared},
        {Chapter::HiddenFactory, false, Area::YggdrasilWyndia, 24u, 16u, 1, 1u, StoryFlag::YggdrasilCommuneDone},
        {Chapter::SeaAndGuild, true, Area::CliffGaist, 20u, 12u, 0, 2u, StoryFlag::GaistDefeated},
        {Chapter::ShisuVoyage, true, Area::ParchShisu, 14u, 10u, 0, 1u, StoryFlag::ShisuDishServed},
        {Chapter::ShisuVoyage, false, Area::ZigBoat, 16u, 20u, 1, 1u, StoryFlag::ZigBoatCrossed},
        {Chapter::BlackShip, true, Area::BlackShipBoost, 22u, 12u, 0, 12u, StoryFlag::BlackShipBoostCleared},
        {Chapter::BlackShip, false, Area::BlackShipAmmonite, 26u, 18u, 1, 2u, StoryFlag::AmmoniteDefeated},
        {Chapter::Dragnier, true, Area::ContainerYard, 30u, 16u, 0, 1u, StoryFlag::ContainerYardCleared},
        {Chapter::Dragnier, false, Area::DragnierElder, 15u, 33u, 1, 2u, StoryFlag::DragnierElderDefeated},
        {Chapter::DesertCaerXhan, true, Area::Oasis, 24u, 23u, 0, 1u, StoryFlag::DragnierElderDefeated},
        {Chapter::DesertCaerXhan, false, Area::DesertManmo, 22u, 16u, 1, 2u, StoryFlag::DesertCrossed},
    }};
    for (const auto& b : kAdultBeats) {
        const auto* prog = reg.Find(b.ch);
        if (b.init) prog->on_init(host);
        RunBeat(*prog, host, b.area, b.x, b.y, b.probe, b.frames);
        CHECK(host.HasFlag(b.flag));
        if (b.ch == Chapter::SeaAndGuild) {
            host.state.script_vars[0] = 2u;
            RunBeat(*prog, host, Area::SteelGrave, 32u, 18u, 1, 1u);
            CHECK_FALSE(host.HasFlag(StoryFlag::ShipPartsComplete));
            host.state.script_vars[0] = 5u;
            RunBeat(*prog, host, Area::SteelGrave, 32u, 18u, 1, 1u);
            CHECK(host.HasFlag(StoryFlag::ShipPartsComplete));
        }
    }
    CHECK(emitter.PrimitiveCount() > 0u);
    CHECK(HasAction(host, ScenarioAction::Kind::AdvanceScenario, Id(Chapter::HiddenFactory), true));
    RunBeat(*reg.Find(Chapter::DesertCaerXhan), host, Area::CaerXhanLift, 18u, 12u, 2, 1u);
    CHECK(host.HasFlag(StoryFlag::CaerXhanLiftCleared));
    CHECK(HasAction(host, ScenarioAction::Kind::AdvanceScenario, Id(Chapter::MyriaStation), true));

    // Accept Myria (Bad Ending).
    {
        PsxPrimEmitter bad_em;
        ScenarioHost bad_host{.prim_emitter = &bad_em};
        const auto* s15 = reg.Find(Chapter::MyriaStation);
        s15->on_init(bad_host);
        bad_host.state.script_vars[0] = Id(MyriaEndingChoice::Accept);
        RunBeat(*s15, bad_host, Area::MyriaStationRoom, 49u, 40u, 2, 1u);
        CHECK(bad_host.HasFlag(StoryFlag::EndingBadAccepted));
        CHECK_FALSE(bad_host.HasFlag(StoryFlag::MyriaFinalDefeated));
        CHECK(bad_em.ActivePaletteFadeCount() == 1u);
        CHECK(HasAction(bad_host, ScenarioAction::Kind::FadeOut));
    }

    // Refuse Myria -> Final Boss -> Credits -> Clear Save -> Rematch -> NG+.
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
    host.state.script_vars[0] = 4u;
    host.SetFlag(10u, true);
    host.SetFlag(22u, true);
    for (u32 i = 0u; i < 5u; ++i) s17->on_frame(host);
    CHECK(host.HasFlag(StoryFlag::EndingGoodComplete));
    for (u32 i = 0u; i < 4u; ++i) s17->on_frame(host);
    CHECK(host.HasFlag(StoryFlag::CreditsRollComplete));
    s17->on_frame(host);
    CHECK(host.HasFlag(StoryFlag::ClearSaveComplete));
    CHECK_FALSE(host.TestFlag(10u));
    CHECK_FALSE(host.TestFlag(22u));
    s17->on_frame(host);
    CHECK(HasAction(host, ScenarioAction::Kind::AdvanceScenario, Id(Chapter::NewGamePlus), true));

    EndingCreditsState credits{.total_lines = 4u};
    emitter.BeginFrame();
    u32 ticks = 0u;
    while (!StepEndingCredits(credits, &emitter)) ++ticks;
    CHECK(credits.finished);
    CHECK(credits.line_index == 4u);
    CHECK(ticks == (4u * kCreditsLayout.line_height_px) - 1u);
    CHECK(emitter.PrimitiveCount() > 0u);

    const auto* s16 = reg.Find(Chapter::AdultTransition);
    s16->on_init(host);
    CHECK(s16->probe_position(host, 10u, 10u) == 0);
    s16->on_frame(host);

    const auto* s18 = reg.Find(Chapter::PostGameRematch);
    s18->on_init(host);
    RunBeat(*s18, host, Area::MyriaStationRoom, 49u, 40u, 0, 2u);

    const auto* s19 = reg.Find(Chapter::NewGamePlus);
    s19->on_init(host);
    host.state.pressed_mask = 0x0800u;
    RunBeat(*s19, host, kClearSave.spawn.area, 15u, 33u, 3, 1u);
    CHECK(host.HasFlag(StoryFlag::NewGamePlusArmed));

    const NewGamePlusResult ngp = BuildNewGamePlusCarryover(
        host, {.clear_count = 1u, .zenny = 45000u, .unlocked_gene_mask = 0x3FFFFu, .unlocked_master_mask = 0x0FFFu});
    CHECK(ngp.start_scenario_id == Id(Chapter::DaunaMine));
    CHECK(ngp.start_area_id == Id(Area::DaunaMineEntrance));
    CHECK(ngp.clear_count == 2u);
    CHECK(ngp.zenny == 45000u);
    CHECK(ngp.unlocked_gene_mask == 0x3FFFFu);
    CHECK(ngp.unlocked_master_mask == 0x0FFFu);
    CHECK(ngp.clear_flag_set);
    CHECK(host.HasFlag(StoryFlag::ClearSaveComplete));
    CHECK_FALSE(host.HasFlag(StoryFlag::MyriaFinalDefeated));
    CHECK_FALSE(host.HasFlag(StoryFlag::DesertCrossed));
}

TEST_CASE("area130 Shisu cooking and area189 Desert of Death compass match retail") {
    auto eval_shisu = [](std::initializer_list<ShisuIngredient> ings) {
        ShisuCookingState st{};
        for (auto ing : ings) ShisuAddIngredient(st, ing);
        return st;
    };
    auto perfect = eval_shisu({ShisuIngredient::Horseradish, ShisuIngredient::Mackerel, ShisuIngredient::Angler,
                               ShisuIngredient::Vinegar, ShisuIngredient::ShalySeed});
    CHECK(ShisuEvaluateDish(perfect) == ShisuDishGrade::Perfect);
    CHECK(perfect.parch_ring_active);
    CHECK(perfect.shaly_seed_count == 1u);
    PsxPrimEmitter emitter;
    EmitShisuParchSpinFx(perfect, &emitter);
    CHECK(emitter.PrimitiveCount() == 2u);
    auto good = eval_shisu({ShisuIngredient::Horseradish, ShisuIngredient::Mackerel, ShisuIngredient::Vinegar});
    auto failed = eval_shisu({ShisuIngredient::Horseradish, ShisuIngredient::BadHerb});
    CHECK(ShisuEvaluateDish(good) == ShisuDishGrade::Good);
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
    StepDesertNavigation(nav, -1, -1, 16u, &emitter);
    CHECK(nav.water == kDesert.initial_water - kDesert.night_water_drain);
    CHECK(emitter.PrimitiveCount() > 0u);

    emitter.BeginFrame();
    nav.clock = kDesert.day_tick;
    const u16 before_day = nav.water;
    StepDesertNavigation(nav, 0, -1, 16u, &emitter);
    CHECK(nav.water == before_day - kDesert.day_water_drain);
    CHECK(emitter.PrimitiveCount() == 0u);

    nav.water = 1u;
    StepDesertNavigation(nav, 0, 0, 16u, &emitter);
    CHECK(nav.water == 0u);
    for (u32 i = 0u; i < 4u; ++i) StepDesertNavigation(nav, 0, 0, 1u, nullptr);
    CHECK(nav.hp_drain_ticks == 4u);
    CHECK(nav.fatigue_hits == 0u);
    StepDesertNavigation(nav, 0, 0, 1u, nullptr);
    CHECK(nav.fatigue_hits == 1u);

    DesertNavState trans{.clock = static_cast<u16>(kDesert.day_tick - 1u), .water = 50u};
    StepDesertNavigation(trans, 0, 0, 1u, nullptr);
    CHECK(trans.water == static_cast<u16>(50u + kDesert.transition_water_bonus - kDesert.day_water_drain));

    DesertNavState wrap{.cell_x = kDesert.min_x};
    StepDesertNavigation(wrap, -1, 0, 1u, nullptr);
    CHECK(wrap.cell_x == kDesert.max_x);
    StepDesertFacingMove(wrap, 2u, 1u, nullptr);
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

    ProgramRegistry<AreaProgram> adult_reg;
    RegisterAdultAreas(adult_reg);
    const auto* desert_area = adult_reg.Find(Area::DesertOfDeath);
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
}

TEST_CASE("All 124/124 retail bmagic overlays register, hit on schedule, and cover special spells") {
    ProgramRegistry<SpellProgram> reg;
    RegisterAllSpells(reg);
    REQUIRE(reg.Count() == kSpellCount);

    std::array<bool, 7u> seen_cats{};
    std::array<bool, 4u> seen_abrs{};
    for (const auto& entry : reg.Entries()) {
        const SpellProgram& prog = entry.program;
        REQUIRE(reg.Find(prog.magic_id) == &prog);
        REQUIRE(reg.FindByName(prog.name) == &prog);
        seen_cats[static_cast<usize>(prog.category)] = true;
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
    for (bool s : seen_cats) CHECK(s);
    for (bool s : seen_abrs) CHECK(s);

    // Whelp Breath SPRT stream, Kaiser/Tiamat dragon textures, and boss camera shake.
    PsxPrimEmitter emitter;
    SpellState ctx{};
    const auto* whelp = reg.Find(20u);
    BeginSpell(ctx, *whelp, {0.0f, 0.0f, 0.0f}, {3.0f, 0.0f, 0.0f}, &emitter);
    bool saw_sprt = false;
    for (u16 t = 0u; t < whelp->total_ticks; ++t) {
        emitter.BeginFrame();
        (void)whelp->on_tick(*whelp, ctx);
        for (const auto& p : emitter.Primitives()) saw_sprt = saw_sprt || (p.kind == PsxPrimKind::Sprt);
    }
    CHECK(ctx.whelp_stream.task_signal == 1u);
    CHECK(saw_sprt);

    const auto* shift = reg.Find(131u);
    CHECK(shift->uses_dragon_archive);
    CHECK(reg.Find(151u)->uses_dragon_archive);
    auto sample_dragon_tex = [&](spells::DragonForm form) {
        BeginSpell(ctx, *shift, {0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 0.0f}, &emitter);
        ctx.dragon_form = form;
        emitter.BeginFrame();
        (void)shift->on_tick(*shift, ctx);
        return emitter.Primitives()[0].texture_id;
    };
    CHECK(sample_dragon_tex(spells::DragonForm::Kaiser) != sample_dragon_tex(spells::DragonForm::Tiamat));

    for (u32 id : {53u, 222u, 226u}) {
        const auto* bs = reg.Find(id);
        CHECK(bs->has_camera_shake);
        BeginSpell(ctx, *bs, {0.0f, 0.0f, 0.0f}, {2.0f, 0.0f, 0.0f}, &emitter);
        emitter.BeginFrame();
        CHECK(bs->on_tick(*bs, ctx).camera_shook);
        CHECK(ctx.camera_pitch == static_cast<i16>(kDefaultSpellCameraPitch + kSpellCameraShakeDelta));
    }
}

TEST_CASE("All 35/35 retail boss overlays register, transition phases, and implement bespoke mechanics") {
    ProgramRegistry<BossEncounter> reg;
    RegisterAllBosses(reg);
    REQUIRE(reg.Count() == kBossCount);
    for (u32 boss_id : kExpectedBossIds) {
        const auto* prog = reg.Find(boss_id);
        REQUIRE(prog != nullptr);
        REQUIRE(reg.FindByName(prog->name) == prog);
        VerifyBossPhasesAndReplay(*prog);
    }
    for (u32 id : {1u, 2u, 13u, 24u, 31u, 34u, 37u, 51u, 52u, 54u, 55u}) CHECK(reg.Find(id)->part_count >= 2u);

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

    // boss002 claws die with body; boss012 barrier toggles; boss024 single regen; boss031 duel exit.
    BossState c02{};
    reg.Find(2u)->on_init(*reg.Find(2u), c02);
    c02.parts[0].hp = 0;
    reg.Find(2u)->on_tick(*reg.Find(2u), c02);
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
    const BossEndingDecision d13 = b013->on_ending(*b013, c13, 0u, 0u);
    CHECK(d13.exit == BossEndingExit::ToArea);
    CHECK(d13.set_sub_step);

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

    // boss055 Myria phases + overlay part activation.
    PsxPrimEmitter em55;
    BossState c55{.prim_emitter = &em55};
    const auto* b055 = reg.Find(55u);
    CHECK(b055->part_count == 4u);
    CHECK(b055->parts[3].overlay_layer);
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

TEST_CASE("ProgramRegistry live Upsert/Remove, string ownership, runtime beats, and catalog hydration") {
    ProgramRegistry<BossEncounter> bosses;
    RegisterAllBosses(bosses);
    const usize base_bosses = bosses.Count();
    BossEncounter custom_boss{
        .boss_id = 999u, .name = "boss999", .display_name = "Custom Trial Boss", .part_count = 1u};
    CHECK(bosses.Upsert(999u, "boss999", custom_boss));
    CHECK(bosses.Find(999u)->on_init == InitBoss);
    custom_boss.display_name = "Updated Trial Boss";
    CHECK_FALSE(bosses.Upsert(999u, "boss999", custom_boss));
    CHECK(bosses.Find(999u)->display_name == "Updated Trial Boss");
    CHECK(bosses.Remove(999u));
    CHECK(bosses.Count() == base_bosses);

    ProgramRegistry<SpellProgram> spells;
    RegisterAllSpells(spells);
    spells.FindMutable(SpellId::Flare)->total_ticks = 42u;
    CHECK(spells.Find(SpellId::Flare)->total_ticks == 42u);

    // Pure-data scenario + runtime beat editing + script_hook_id/userdata.
    ProgramRegistry<ScenarioProgram> scenarios;
    RegisterChildhoodScenarios(scenarios);
    auto* s2 = scenarios.FindMutable(Chapter::McNeilManor);
    u32 hook_cookie = 42u;
    s2->beats[0].trigger = Cell{11u, 22u};
    s2->beats[0].script_hook_id = "mod.beat.manor_entry"_id;
    s2->beats.push_back(ScenarioBeatSpec{.step = 9u,
                                         .trigger_area = Area::McNeilVillage,
                                         .trigger = {7u, 8u},
                                         .completion_flag = StoryFlag::HideSeekCleared,
                                         .warp_area = Area::WyndiaLower,
                                         .warp = {3u, 4u},
                                         .script_hook_id = "mod.beat.bonus_warp"_id});
    s2->script_hook_id = "mod.scenario.scena02"_id;
    s2->userdata = &hook_cookie;
    ScenarioHost host{};
    s2->Init(host);
    CHECK(host.program == s2);
    CHECK(host.program->script_hook_id == "mod.scenario.scena02"_id);
    CHECK(host.program->userdata == &hook_cookie);
    host.state.area_id = Id(Area::McNeilManorArea);
    CHECK(s2->Probe(host, 54u, 82u) == -1);
    CHECK(s2->Probe(host, 11u, 22u) == 0);
    s2->Tick(host);
    s2->Tick(host);
    CHECK(host.HasFlag(StoryFlag::ManorApproach));
    host.state.area_id = Id(Area::McNeilVillage);
    CHECK(s2->Probe(host, 7u, 8u) == static_cast<i32>(s2->beats.size() - 1u));
    s2->Tick(host);
    CHECK(host.HasFlag(StoryFlag::HideSeekCleared));
    CHECK(HasWarp(host, Area::WyndiaLower));

    // Area rail mutation + custom area + owned long strings.
    ProgramRegistry<AreaProgram> areas;
    RegisterAct1AreaPrograms(areas);
    auto* village = areas.FindMutable(Area::McNeilVillage);
    village->default_rail.target_yaw = 534;
    village->features |= std::to_underlying(AreaFeatureFlags::HasCameraRails);
    AreaScriptContext ctx{.area_id = Id(Area::McNeilVillage), .player_cell_x = 10, .player_cell_y = 10};
    areas.Find(Area::McNeilVillage)->Enter(ctx);
    CHECK(ctx.camera_yaw == 534);

    PsxPrimEmitter emitter;
    CHECK(areas.Upsert(
        201u, "area201",
        AreaProgram{.area_id = 201u,
                    .name = "area201",
                    .display_name = "Custom Arena",
                    .features = std::to_underlying(AreaFeatureFlags::HasCameraRails | AreaFeatureFlags::HasWallTrail),
                    .default_rail = {0, 64, 0, 64, -682, 534},
                    .script_hook_id = "mod.area.hook"_id,
                    .userdata = &hook_cookie}));
    AreaScriptContext cctx{.area_id = 201u, .player_cell_x = 8, .player_cell_y = 9, .prim_emitter = &emitter};
    areas.Find(201u)->Enter(cctx);
    areas.Find(201u)->Tick(cctx);
    CHECK(cctx.camera_yaw == 534);
    CHECK(cctx.program->script_hook_id == "mod.area.hook"_id);
    CHECK(cctx.program->userdata == &hook_cookie);
    CHECK(emitter.CellGetPalette(8u, 9u).has_value());

    ProgramRegistry<FieldPartyPreset> presets;
    {
        Str tmp_name = "dynamic_mod_entry_name_beyond_sso_capacity_1234567890";
        Str tmp_disp = "Dynamic Mod Display Name Beyond SSO Capacity 0987654321";
        scenarios.Upsert(900u, tmp_name, ScenarioProgram{.scenario_id = 900u, .name = tmp_name});
        areas.Upsert(900u, tmp_name, AreaProgram{.area_id = 900u, .name = tmp_name, .display_name = tmp_disp});
        spells.Upsert(
            900u, tmp_name,
            SpellProgram{
                .magic_id = 900u, .name = tmp_name, .script_hook_id = "mod.spell.hook"_id, .userdata = &hook_cookie});
        bosses.Upsert(900u, tmp_name,
                      BossEncounter{.boss_id = 900u,
                                    .name = tmp_name,
                                    .display_name = tmp_disp,
                                    .script_hook_id = "mod.boss.hook"_id,
                                    .userdata = &hook_cookie});
        presets.Upsert(900u, tmp_name, FieldPartyPreset{.id = 900u, .name = tmp_name});
        tmp_name.assign(tmp_name.size(), 'X');
        tmp_disp.assign(tmp_disp.size(), 'Y');
    }
    CHECK(scenarios.Find(900u)->name == "dynamic_mod_entry_name_beyond_sso_capacity_1234567890");
    CHECK(areas.Find(900u)->display_name == "Dynamic Mod Display Name Beyond SSO Capacity 0987654321");
    CHECK(spells.Find(900u)->name == "dynamic_mod_entry_name_beyond_sso_capacity_1234567890");
    CHECK(spells.Find(900u)->userdata == &hook_cookie);
    CHECK(bosses.Find(900u)->display_name == "Dynamic Mod Display Name Beyond SSO Capacity 0987654321");
    CHECK(bosses.Find(900u)->userdata == &hook_cookie);
    CHECK(presets.Find(900u)->name == "dynamic_mod_entry_name_beyond_sso_capacity_1234567890");

    // Catalog hydration overrides retail entries, registers customs, keeps untouched defaults.
    sim::PrototypeDb db{};
    bof3::core::StableIdRegistry ids{};
    SeedBossPrototypes(bosses, db, &ids);
    SeedSpellPrototypes(spells, db, &ids);
    sim::PrototypeRecord boss_patch{};
    boss_patch.strings["display_name"] = "Empowered Gary & Mogu";
    boss_patch.flags["has_retreat_hp"] = true;
    REQUIRE(db.Patch("boss", "boss001", boss_patch, "test_mod"));
    sim::PrototypeRecord mod_boss{};
    mod_boss.category = "boss";
    mod_boss.id = "test_mod:solar_wyrm";
    mod_boss.strings["display_name"] = "Solar Wyrm";
    mod_boss.numbers["part_count"] = 2.0;
    mod_boss.strings["part_0_name"] = "Wyrm Core";
    mod_boss.strings["part_1_name"] = "Wyrm Wings";
    db.Upsert(mod_boss, "test_mod");
    sim::PrototypeRecord spell_patch{};
    spell_patch.numbers["total_ticks"] = 44.0;
    spell_patch.numbers["impact_tick"] = 20.0;
    spell_patch.numbers["tint_r"] = 120.0;
    REQUIRE(db.Patch("spell", "magic001", spell_patch, "test_mod"));
    sim::PrototypeRecord mod_spell{};
    mod_spell.category = "ability";
    mod_spell.id = "test_mod:nova_burst";
    mod_spell.strings["name"] = "Nova Burst";
    mod_spell.numbers["total_ticks"] = 40.0;
    mod_spell.numbers["impact_tick"] = 18.0;
    db.Upsert(mod_spell, "test_mod");
    ids.RegisterFromCatalog(db);
    db.Freeze();
    HydrateFromCatalog(bosses, db, &ids);
    HydrateFromCatalog(spells, db, &ids);

    CHECK(bosses.Find(1u)->display_name == "Empowered Gary & Mogu");
    CHECK(bosses.Find(1u)->has_retreat_hp);
    CHECK(bosses.Find(1u)->has_floor_charring);
    CHECK(bosses.Find(2u)->display_name == "Nue");
    const auto* wyrm = bosses.Find(ids.FindNumericId("boss", "test_mod:solar_wyrm").value());
    CHECK(wyrm->display_name == "Solar Wyrm");
    CHECK(wyrm->parts[1].name == "Wyrm Wings");
    CHECK(spells.Find(1u)->total_ticks == 44u);
    CHECK(spells.Find(1u)->tint_r == 120u);
    CHECK(spells.Find(1u)->has_palette_fade);
    const auto* nova = spells.Find(ids.FindNumericId("ability", "test_mod:nova_burst").value());
    CHECK(nova->name == "Nova Burst");
    CHECK(nova->impact_tick == 18u);
}

TEST_CASE("bof3_battle: RNG jitter, CommandRing, magic defense, items, rewards, and battle loop") {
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
    CHECK(draws[0].selected);
    CHECK(draws[0].label == "Attack");
    CHECK(draws[0].sprite.texture_id == 0x99887766ULL);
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
    CHECK(d_high <= (d_low / 2) + 1);

    // Items, XP ceiling split, Zenny/loot deposits.
    BattleRoster roster{};
    const BattlerId ryu = SpawnBattler(roster, true, 0u, 80, 20, 40, 12, 20, 15);
    const BattlerId rei = SpawnBattler(roster, true, 1u, 0, 10, 15, 10, 20, 12);
    const BattlerId teepo = SpawnBattler(roster, true, 2u, 60, 15, 14, 9, 12, 16);
    const BattlerId goblin = SpawnBattler(roster, false, 0u, 60, 10, 10, 8, 9, 10, 1u);

    GameContent content{};
    content.items = {
        Item{.name = "Molotov",
             .id = 42u,
             .category = 0u,
             .price = 0,
             .pwr = 0,
             .def = 0,
             .agl = 0,
             .magnitude = 35u,
             .elements = 1u,
             .flags = kItemFlagOffensive},
        Item{.name = "Herb", .id = 1u, .category = 0u, .price = 0, .pwr = 0, .def = 0, .agl = 0, .magnitude = 40u},
    };
    party::Inventory inv{.currency = 50};
    (void)party::AddStack(inv, "item.0.42"_id, 2);
    (void)party::AddStack(inv, "item.0.1"_id, 2);

    const auto off_res = CombatResolver::ResolveItem(roster, &content, ryu,
                                                     {.kind = ActionKind::Item, .action_id = 42u, .target = goblin},
                                                     FormationId::Normal, CombatOptions{}, rng, &inv);
    CHECK(off_res.executed);
    CHECK(off_res.hit);
    CHECK(off_res.item_consumed);
    CHECK(roster.Find(goblin)->vitals.hp < 60);
    CHECK(party::StackCount(inv, "item.0.42"_id) == 1);

    roster.Find(ryu)->vitals.hp = 30;
    CHECK(CombatResolver::ResolveItem(roster, &content, ryu, {.kind = ActionKind::Item, .action_id = 1u, .target = ryu},
                                      FormationId::Normal, CombatOptions{}, rng, &inv)
              .healed);
    CHECK(roster.Find(ryu)->vitals.hp == 70);

    CHECK(CombatResolver::DivideExperienceAmongSurvivors(100, 3u) == 34);
    CHECK(CombatResolver::DivideExperienceAmongSurvivors(90, 3u) == 30);
    CHECK(CombatResolver::DivideExperienceAmongSurvivors(100, 0u) == 0);

    Enemy slime{
        .name = "Eye Goo", .id = 7u, .xp = 51, .money = 120, .drop = Loot{.id = 9u, .category = 0u, .rate = 100u}};
    const std::array<BattlerId, 3> party_ids{ryu, rei, teepo};
    CombatResolver resolver{};
    const auto rewards =
        resolver.AwardVictory(roster, std::span<const Enemy>(&slime, 1u), party_ids, CombatOptions{}, rng, &inv);
    CHECK(rewards.survivor_count == 2u);
    CHECK(rewards.xp_per_survivor == 26);
    CHECK(roster.Find(ryu)->experience.total_exp == 26);
    CHECK(roster.Find(rei)->experience.total_exp == 0);
    CHECK(inv.currency == 170);
    CHECK(party::StackCount(inv, "item.0.9"_id) == 1);

    // batl_ini/sub/end loop, boss001 collapse, Act 1 spells, and source_catalog.
    const std::array<BattlerId, 1> allies{ryu};
    const std::array<BattlerId, 1> enemies{goblin};
    roster.Find(goblin)->vitals.hp = 10;
    TurnScheduler sched{};
    CHECK(BattleSetup::Initialize(roster, allies, BattleInitRequest{}, sched, rng).ready);
    const std::array<std::pair<BattlerId, CommandChoice>, 1> committed{
        {{ryu, {.kind = ActionKind::Attack, .target = goblin}}}};
    BattleRound::Begin(roster, allies, enemies, committed, TurnOrderOptions{}, sched, rng);
    u8 esc = 0u;
    CHECK(BattleRound::Step({.roster = roster,
                             .allies = allies,
                             .enemies = enemies,
                             .committed = committed,
                             .formation = FormationId::Normal,
                             .escape_attempts = esc,
                             .is_scripted = false,
                             .opts = {},
                             .scheduler = sched,
                             .resolver = resolver,
                             .rng = rng})
              .victory);
    VictoryState end =
        BattleVictory::Begin(roster, std::span<const Enemy>(&slime, 1u), allies, {}, resolver, rng, &inv);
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
    spells::PsxPrimEmitter g_em{};
    GaryMoguBoss::StepGaryCollapse(gary, 12, &g_em);
    for (u16 i = 0u; i <= kGaryMogu.mogu_char_timer; ++i) GaryMoguBoss::StepMoguCollapse(gary, 12);
    CHECK(gary.mogu.charred);
    GaryMoguBoss::StepGaryCollapse(gary, 12, &g_em);
    CHECK(gary.gary.charred);
    CHECK(g_em.Size() == 2u);

    const auto act1_spells = ChildhoodSpells::AllSpells();
    CHECK(act1_spells.size() == 14u);
    for (const ChildhoodSpellDesc& sp : act1_spells) {
        ChildhoodSpellState st{};
        ChildhoodSpells::Begin(st, sp.magic_id, 80, 120, 220, 110);
        spells::PsxPrimEmitter sp_em{};
        bool impacted = false;
        while (!st.finished) impacted = ChildhoodSpells::StepTick(st, sp_em) || impacted;
        CHECK(impacted);
        CHECK(sp_em.Size() > 0u);
    }
    CHECK(bof3::AllSourceRefs().size() >= 80u);
    CHECK(bof3::FindSourceByID("dauna_mine")->old_module == "SCENA00");
    CHECK(bof3::FindSourceByModule("BOSS034")->retail_id == 34u);
    CHECK(bof3::FindSourceByOldSymbol("Party_GetWalkType")->old_module == "SLUS_004.22");
    CHECK(bof3::FindSourceByRetailIndex("area", 24u)->old_module == "AREA024");
    CHECK_FALSE(bof3::SearchSourceRefs("BOSS034").empty());
}

TEST_CASE("bof3_battle: AI reactions, status/buff/AoE targeting, inventory gate, and unbounded roster sync") {
    GameContent content = MakeStatusSpellContent();
    content.abilities.push_back(Ability{.name = "Heal All",
                                        .id = kAbilityHeal,
                                        .cost = 4u,
                                        .power = 30u,
                                        .elements = 0u,
                                        .type = 0u,
                                        .flags = 1u,
                                        .ability_flags = 0u});
    content.abilities.push_back(Ability{.name = "Protect All",
                                        .id = kAbilityProtect,
                                        .cost = 4u,
                                        .power = 0u,
                                        .elements = 0u,
                                        .type = 0u,
                                        .flags = 0u,
                                        .ability_flags = 0u});
    content.items.push_back(
        Item{.name = "Herb", .id = 1u, .category = 0u, .price = 0, .pwr = 0, .def = 0, .agl = 0, .magnitude = 40u});

    BattleRoster roster{};
    const BattlerId peco = SpawnBattler(roster, true, 0u, 200, 40, 30, 20, 12, 25, 0u, 6u, 10);
    const BattlerId nina = SpawnBattler(roster, true, 1u, 100, 30, 20, 12, 14, 30, 0u, 1u, 10);
    const BattlerId foe = SpawnBattler(roster, false, 0u, 120, 20, 16, 10, 10, 12, 50u, 0u, 8);
    roster.Find(peco)->vitals.hp = 100;
    roster.Find(nina)->vitals.hp = 40;
    roster.Find(foe)->vitals.hp = 40;

    Enemy foe_def{.name = "MageGoblin", .id = 50u, .hp = 120, .ap = 20u, .skills = {91u}};
    foe_def.reactions.push_back(Tactics{.skills = {91u, 91u, 91u, 91u}, .condition = 1u, .value = 50u});
    const std::array<BattlerId, 2> allies{peco, nina};
    const std::array<BattlerId, 1> enemies{foe};
    const std::array<Enemy, 1> enemy_defs{foe_def};
    CombatResolver resolver{};
    sim::DeterministicRng rng{0x12345678ULL, sim::RngMode::Original};

    // Sleep -> wake on hit, Might buff, Purify cleanse.
    bool slept = false;
    for (i32 i = 0; i < 16 && !slept; ++i)
        slept = CombatResolver::ResolveMagic(roster, &content, peco,
                                             {.kind = ActionKind::Ability, .action_id = kAbilitySleep, .target = foe},
                                             allies, enemies, FormationId::Normal, {}, rng)
                    .status_applied;
    REQUIRE(slept);
    CHECK((roster.Find(foe)->ailments.mask & kBattleStatusSleeping) != 0u);
    CHECK(resolver.ResolveAttack(roster, peco, foe, allies, FormationId::Normal, {}, rng).hit);
    CHECK((roster.Find(foe)->ailments.mask & kBattleStatusSleeping) == 0u);

    const i64 pwr_before = roster.Find(peco)->stats.power;
    CHECK(CombatResolver::ResolveMagic(roster, &content, peco,
                                       {.kind = ActionKind::Ability, .action_id = kAbilityMight, .target = peco},
                                       allies, enemies, FormationId::Normal, {}, rng)
              .buff_applied);
    CHECK(roster.Find(peco)->stats.power > pwr_before);

    roster.Find(peco)->ailments.mask = kBattleStatusPoisoned | kBattleStatusBlind;
    (void)CombatResolver::ResolveMagic(roster, &content, peco,
                                       {.kind = ActionKind::Ability, .action_id = kAbilityPurify, .target = peco},
                                       allies, enemies, FormationId::Normal, {}, rng);
    CHECK(roster.Find(peco)->ailments.mask == 0u);

    // AoE Heal/Protect target allies only.
    const i64 foe_hp_before = roster.Find(foe)->vitals.hp;
    const i64 foe_def_before = roster.Find(foe)->stats.defense;
    CHECK(CombatResolver::ResolveMagic(roster, &content, nina,
                                       {.kind = ActionKind::Ability, .action_id = kAbilityHeal, .target_all = true},
                                       allies, enemies, FormationId::Normal, {}, rng)
              .healed);
    CHECK(roster.Find(nina)->vitals.hp > 40);
    CHECK(roster.Find(foe)->vitals.hp == foe_hp_before);
    CHECK(CombatResolver::ResolveMagic(roster, &content, nina,
                                       {.kind = ActionKind::Ability, .action_id = kAbilityProtect, .target_all = true},
                                       allies, enemies, FormationId::Normal, {}, rng)
              .buff_applied);
    CHECK(roster.Find(foe)->stats.defense == foe_def_before);

    // Empty / null inventory refuses item use; sleeping/paralyzed foe never counters.
    party::Inventory empty_inv{};
    CHECK_FALSE(CombatResolver::ResolveItem(roster, &content, nina,
                                            {.kind = ActionKind::Item, .action_id = 1u, .target = nina},
                                            FormationId::Normal, {}, rng, &empty_inv)
                    .executed);
    CHECK_FALSE(CombatResolver::ResolveItem(roster, &content, nina,
                                            {.kind = ActionKind::Item, .action_id = 1u, .target = nina},
                                            FormationId::Normal, {}, rng, nullptr)
                    .executed);
    roster.Find(foe)->flags.can_counter = true;
    roster.Find(foe)->flags.reprisal_pct = 100u;
    for (u32 status : {kBattleStatusSleeping, kBattleStatusParalyzed}) {
        roster.Find(foe)->vitals.hp = 100;
        roster.Find(foe)->ailments.mask = status;
        const auto atk = resolver.ResolveAttack(roster, peco, foe, allies, FormationId::Normal, {}, rng);
        CHECK(atk.hit);
        CHECK_FALSE(atk.countered);
    }

    // Enemy low-HP AI reaction casts Flare.
    roster.Find(foe)->vitals.hp = 40;
    roster.Find(foe)->ailments.mask = 0u;
    TurnScheduler sched{};
    sched.Reset(false, false);
    const std::array<std::pair<BattlerId, CommandChoice>, 2> committed{
        {{peco, {.kind = ActionKind::Defend, .target = peco}}, {nina, {.kind = ActionKind::Defend, .target = nina}}}};
    BattleRound::Begin(roster, allies, enemies, committed, {}, sched, rng);
    u8 esc = 0u;
    bool cast_flare = false;
    bool round_ended = false;
    for (i32 s = 0; s < 8 && !round_ended; ++s) {
        const auto out = BattleRound::Step({.roster = roster,
                                            .content = &content,
                                            .allies = allies,
                                            .enemies = enemies,
                                            .committed = committed,
                                            .formation = FormationId::Normal,
                                            .escape_attempts = esc,
                                            .is_scripted = false,
                                            .opts = {},
                                            .scheduler = sched,
                                            .resolver = resolver,
                                            .rng = rng,
                                            .enemy_defs = enemy_defs});
        cast_flare = cast_flare ||
                     (out.acted_actor == foe && out.acted_kind == ActionKind::Ability && out.acted_ability_id == 91u);
        round_ended = out.round_finished;
    }
    CHECK(cast_flare);
    CHECK(round_ended);

    // Unbounded BattleRoster syncs 5 allies & 10 enemies without retail caps.
    party::PartyRoster pr{};
    for (u32 i = 0u; i < 5u; ++i) {
        party::Character ch{};
        ch.identity.character_id = i;
        ch.base.max_hp = 120 + static_cast<i64>(i) * 10;
        ch.base.max_ap = 30;
        ch.vitals = {.hp = ch.base.max_hp, .ap = 30};
        REQUIRE(pr.AddMember(pr.CreateCharacter(std::move(ch)), true));
    }
    BattleRoster big{};
    const auto synced = big.SyncFromParty(pr);
    REQUIRE(synced.size() == 5u);
    for (u32 i = 0u; i < 10u; ++i) (void)SpawnBattler(big, false, static_cast<u8>(i), 50, 10, 10, 5, 8, 5, i + 1u);
    CHECK(big.LivingAllies().size() == 5u);
    CHECK(big.LivingEnemies().size() == 10u);
    big.Find(synced[0])->vitals.hp = 42;
    big.Find(synced[0])->ailments.mask = kBattleStatusPoisoned;
    big.SyncBackToParty(pr);
    CHECK(pr.Find(pr.active_members[0])->vitals.hp == 42);
    CHECK(pr.Find(pr.active_members[0])->ailments.mask == kBattleStatusPoisoned);
}

TEST_CASE("Scenario progression, softlock recovery, trigger rects, and persistent 2D ortho FX") {
    ProgramRegistry<ScenarioProgram> scenarios;
    ProgramRegistry<BossEncounter> bosses;
    RegisterAllScenarioPrograms(scenarios);
    RegisterAllBosses(bosses);
    REQUIRE(scenarios.Count() == 20u);

    // Every newly wired boss/encounter ID resolves to its registered retail boss overlay.
    for (const Encounter enc :
         {kStoryEncounter.operator_boss, kStoryEncounter.rocky, kStoryEncounter.pooch, kStoryEncounter.bully_trio,
          kStoryEncounter.guardian, kStoryEncounter.mikba, kStoryEncounter.gaist, kStoryEncounter.angler,
          kStoryEncounter.elder, kStoryEncounter.ammonite, kStoryEncounter.huge_slug, kStoryEncounter.sample_4,
          kStoryEncounter.manmo, kStoryEncounter.elder_archmage, kStoryEncounter.chimera, kStoryEncounter.teepo,
          kStoryEncounter.dragon_lord, kStoryEncounter.myria}) {
        CHECK(bosses.Find(Id(enc)) != nullptr);
    }

    // SCENA00 Operator arc.
    {
        ScenarioHost h{};
        const auto* s0 = scenarios.Find(Chapter::DaunaMine);
        s0->Init(h);
        h.state.area_id = Id(kStoryArea.dauna_mine_adult);
        CHECK(s0->Probe(h, 47u, 29u) == 4);
        s0->Tick(h);
        CHECK(HasAction(h, ScenarioAction::Kind::StartBattle, Id(kStoryEncounter.operator_boss), true));
        s0->Tick(h);
        s0->Tick(h);
        CHECK(h.HasFlag(kStoryFlagExt.dauna_operator_defeated));
        CHECK_FALSE(h.state.script_active);
    }

    // SCENA01 softlock fixes: cabin rest unlocked party sizes (1 and 5), stale var recovery,
    // Bunyan plate Rei check, rooftop party setup recovery, and Mount Glaus Nue.
    {
        ScenarioHost h{};
        const auto* s1 = scenarios.Find(Chapter::CedarWoods);
        s1->Init(h);
        for (const u32 ps : {1u, 5u}) {
            h.state.area_id = Id(Area::CedarWoodsHouse);
            CHECK(s1->Probe(h, 5u, 5u) == 0);
            h.state.party_size = ps;
            h.state.script_vars[0] = 0x64u;
            h.state.fade_busy = false;
            h.state.xa_idle = true;
            for (u32 i = 0u; i < 4u; ++i) s1->Tick(h);
            CHECK_FALSE(h.state.script_active);
        }
        // Unexpected prompt value releases cleanly instead of softlocking.
        CHECK(s1->Probe(h, 5u, 5u) == 0);
        h.state.script_vars[0] = 0x77u;
        h.state.message_busy = false;
        s1->Tick(h);
        CHECK_FALSE(h.state.script_active);

        // Bunyan plate rejects non-Rei cleanly and grants Plate item to Rei.
        h.state.area_id = Id(Area::CedarWoodsBunyan);
        h.leader_facing = 7u;
        h.leader_char_id = kStoryChar.ryu;
        h.party_char_ids = {kStoryChar.ryu};
        CHECK(s1->Probe(h, 50u, 22u) == 4);
        s1->Tick(h);
        s1->Tick(h);
        CHECK_FALSE(h.state.script_active);
        CHECK_FALSE(h.HasFlag(kStoryFlagExt.cedar_bunyan_plate_delivered));

        h.leader_char_id = kStoryChar.rei;
        h.party_char_ids = {kStoryChar.rei};
        CHECK(s1->Probe(h, 51u, 22u) == 4);
        s1->Tick(h);
        s1->Tick(h);
        CHECK(h.HasFlag(kStoryFlagExt.cedar_bunyan_plate_delivered));
        CHECK(h.ItemCount(kStoryItem.cat_item, kStoryItem.plate) == 1u);

        // Rooftop rect trigger + setup failure recovery forces script_vars[0] == 3.
        h.state.area_id = Id(Area::McNeilManorRoofAct1);
        h.party_setup_failed = true;
        CHECK(s1->Probe(h, 27u, 12u) == 3);
        s1->Tick(h);
        CHECK(h.state.script_vars[0] == 3u);
        s1->Tick(h);
        CHECK(h.HasFlag(StoryFlag::McNeilRoofEscaped));

        // Mount Glaus Nue encounter.
        h.state.area_id = Id(kStoryArea.mount_glaus);
        CHECK(s1->Probe(h, 30u, 26u) == 5);
        s1->Tick(h);
        s1->Tick(h);
        CHECK(h.HasFlag(kStoryFlagExt.cedar_nue_mount_glaus_defeated));
    }

    // SCENA02 Rocky & Pooch, SCENA06 Bully Trio, SCENA08 Guardian/Adult Rei & Mikba.
    {
        ScenarioHost h{};
        const auto* s2 = scenarios.Find(Chapter::McNeilManor);
        s2->Init(h);
        RunBeat(*s2, h, Area::McNeilManorCourtyard, 8u, 15u, 4, 2u);
        CHECK(h.HasFlag(kStoryFlagExt.manor_rocky_defeated));
        CHECK(HasAction(h, ScenarioAction::Kind::StartBattle, Id(kStoryEncounter.rocky), true));
        RunBeat(*s2, h, Area::McNeilManor, 65u, 40u, 5, 2u);
        CHECK(h.HasFlag(kStoryFlagExt.manor_pooch_defeated));
        CHECK(HasAction(h, ScenarioAction::Kind::StartBattle, Id(kStoryEncounter.pooch), true));

        const auto* s6 = scenarios.Find(Chapter::Rhapala);
        s6->Init(h);
        RunBeat(*s6, h, Area::MaekyssGorge, 33u, 25u, 4, 2u);
        CHECK(h.HasFlag(kStoryFlagExt.maekyss_bully_defeated));
        CHECK(HasAction(h, ScenarioAction::Kind::StartBattle, Id(kStoryEncounter.bully_trio), true));

        const auto* s8 = scenarios.Find(Chapter::AdultTimeskip);
        s8->Init(h);
        RunBeat(*s8, h, Area::OgreRoad, 68u, 57u, 3, 2u);
        CHECK(h.HasFlag(kStoryFlagExt.adult_weretiger_guardian_defeated));
        CHECK(HasAction(h, ScenarioAction::Kind::StartBattle, Id(kStoryEncounter.guardian), true));
        RunBeat(*s8, h, kStoryArea.mikba_checkpoint, 22u, 26u, 4, 2u);
        CHECK(h.HasFlag(kStoryFlagExt.adult_mikba_defeated));
        CHECK(HasAction(h, ScenarioAction::Kind::StartBattle, Id(kStoryEncounter.mikba), true));
    }

    // SCENA10 softlocks: Garr flashback recovery, Deis meeting, Angel Tower keys,
    // Angler, Dock Briefing Memo, and retail 5-part ship stock requirement.
    {
        ScenarioHost h{};
        const auto* s10 = scenarios.Find(Chapter::SeaAndGuild);
        s10->Init(h);

        h.state.area_id = Id(kStoryArea.garr_deis_scene);
        h.party_setup_failed = true;
        CHECK(s10->Probe(h, 25u, 18u) == 2);
        s10->Tick(h);
        CHECK(h.state.script_vars[0] == 0x19u);
        CHECK(h.state.sub_step == 5u);

        h.state.area_id = Id(kStoryArea.deis_room);
        h.party_setup_failed = false;
        h.FinishStep();
        CHECK(s10->Probe(h, 56u, 36u) == 3);
        s10->Tick(h);
        CHECK(h.HasFlag(kStoryFlagExt.deis_meeting_cleared));

        // Angel Tower outside without Garr releases cleanly; with Garr unlocks keys.
        h.state.area_id = Id(kStoryArea.angel_tower_outside);
        h.party_char_ids = {kStoryChar.ryu};
        CHECK(s10->Probe(h, 35u, 61u) == 4);
        s10->Tick(h);
        CHECK_FALSE(h.state.script_active);
        CHECK(h.state.script_vars[0] == 0x10u);

        h.party_char_ids = {kStoryChar.ryu, kStoryChar.garr};
        CHECK(s10->Probe(h, 69u, 35u) == 4);
        s10->Tick(h);
        CHECK(h.HasFlag(kStoryFlagExt.angel_tower_keys_unlocked));

        RunBeat(*s10, h, kStoryArea.steel_beach, 2u, 108u, 5, 2u);
        CHECK(h.HasFlag(kStoryFlagExt.angler_defeated));
        CHECK(HasAction(h, ScenarioAction::Kind::StartBattle, Id(kStoryEncounter.angler), true));

        RunBeat(*s10, h, Area::MachineGuildDock, 81u, 9u, 6, 1u);
        CHECK(h.HasFlag(kStoryFlagExt.dock_briefing_cleared));
        CHECK(h.ItemCount(kStoryItem.cat_vital, kStoryItem.vital_memo) == 1u);

        h.state.script_vars[0] = 0u;
        h.SetItemCount(kStoryItem.cat_item, kStoryItem.part_a, 2u);
        h.SetItemCount(kStoryItem.cat_item, kStoryItem.part_c, 3u);
        h.SetItemCount(kStoryItem.cat_item, kStoryItem.part_d, 2u);
        h.SetItemCount(kStoryItem.cat_item, kStoryItem.part_f, 1u);
        h.SetItemCount(kStoryItem.cat_item, kStoryItem.part_h, 2u);
        RunBeat(*s10, h, Area::SteelGrave, 32u, 18u, 1, 1u);
        CHECK(h.HasFlag(StoryFlag::ShipPartsComplete));
    }

    // SCENA11 Shisu ingredients, SCENA12 Black Ship Momo boost + switch, SCENA14 Dragon Lord.
    {
        ScenarioHost h{};
        const auto* s11 = scenarios.Find(Chapter::ShisuVoyage);
        s11->Init(h);
        h.state.area_id = Id(Area::ParchShisu);
        CHECK(s11->Probe(h, 48u, 25u) == 2);
        s11->Tick(h);
        CHECK_FALSE(h.state.script_active);
        CHECK_FALSE(h.HasFlag(kStoryFlagExt.shisu_cafe_cleared));
        h.SetItemCount(kStoryItem.cat_item, kStoryItem.shaly_seed, 1u);
        h.SetItemCount(kStoryItem.cat_item, kStoryItem.vinegar, 1u);
        h.SetItemCount(kStoryItem.cat_item, kStoryItem.horseradish, 1u);
        h.SetItemCount(kStoryItem.cat_item, kStoryItem.mackerel, 1u);
        RunBeat(*s11, h, Area::ParchShisu, 48u, 25u, 2, 2u);
        CHECK(h.HasFlag(kStoryFlagExt.shisu_cafe_cleared));
        RunBeat(*s11, h, kStoryArea.legendary_mariner_hut, 36u, 37u, 3, 1u);
        CHECK(h.HasFlag(kStoryFlagExt.shisu_mariner_cleared));

        const auto* s12 = scenarios.Find(Chapter::BlackShip);
        s12->Init(h);
        h.leader_char_id = kStoryChar.momo;
        h.state.area_id = Id(Area::BlackShipBoost);
        CHECK(s12->Probe(h, 9u, 90u) == 0);
        s12->Tick(h);
        CHECK(h.state.sub_step == 5u);
        CHECK(h.effects.glow_active);
        for (u32 i = 0u; i < 11u; ++i) s12->Tick(h);
        CHECK(h.HasFlag(StoryFlag::BlackShipBoostCleared));
        RunBeat(*s12, h, Area::BlackShipAmmonite, 57u, 71u, 2, 1u);
        CHECK(h.HasFlag(kStoryFlagExt.black_ship_switch_toggled));

        const auto* s14 = scenarios.Find(Chapter::DesertCaerXhan);
        s14->Init(h);
        RunBeat(*s14, h, Area::EdenTeepo, 44u, 39u, 3, 2u);
        CHECK(h.HasFlag(kStoryFlagExt.arwan_defeated));
        RunBeat(*s14, h, Area::EdenTeepo, 37u, 39u, 4, 2u);
        CHECK(h.HasFlag(kStoryFlagExt.dragon_lord_defeated));
        CHECK(HasAction(h, ScenarioAction::Kind::StartBattle, Id(kStoryEncounter.dragon_lord), true));
        CHECK(h.ItemCount(kStoryItem.cat_vital, kStoryItem.vital_card_key_a) == 1u);
    }

    // SCENA15 Sample 4, Elder Archmage, separate Teepo vs Dragon Lord, Visions fallback,
    // undecided Myria choice release, and companion room talks.
    {
        ScenarioHost h{};
        const auto* s15 = scenarios.Find(Chapter::MyriaStation);
        s15->Init(h);
        RunBeat(*s15, h, Area::EdenTeepo, 24u, 14u, 1, 2u);
        CHECK(HasAction(h, ScenarioAction::Kind::StartBattle, Id(kStoryEncounter.teepo), true));
        RunBeat(*s15, h, Area::MyriaWorkers, 7u, 19u, 3, 2u);
        CHECK(h.HasFlag(kStoryFlagExt.myria_sample4_defeated));
        CHECK(HasAction(h, ScenarioAction::Kind::StartBattle, Id(kStoryEncounter.sample_4), true));
        RunBeat(*s15, h, Area::MyriaChimera, 28u, 22u, 4, 2u);
        CHECK(h.HasFlag(kStoryFlagExt.myria_archmage_defeated));
        CHECK(HasAction(h, ScenarioAction::Kind::StartBattle, Id(kStoryEncounter.elder_archmage), true));
        RunBeat(*s15, h, Area::EdenTeepo, 37u, 39u, 5, 2u);
        CHECK(h.HasFlag(kStoryFlagExt.dragon_lord_defeated));
        CHECK(HasAction(h, ScenarioAction::Kind::StartBattle, Id(kStoryEncounter.dragon_lord), true));

        // Station Visions fallback sets script_vars[0] == 0x0E when party setup fails.
        h.party_setup_failed = true;
        h.state.area_id = Id(Area::MyriaAfterSamples);
        CHECK(s15->Probe(h, 46u, 109u) == 6);
        s15->Tick(h);
        CHECK(h.state.script_vars[0] == 0x0Eu);
        s15->Tick(h);
        CHECK_FALSE(h.state.script_active);

        // Undecided Myria choice exits cleanly instead of hanging.
        h.state.script_vars[0] = Id(MyriaEndingChoice::Undecided);
        h.state.message_busy = false;
        h.state.area_id = Id(Area::MyriaStationRoom);
        CHECK(s15->Probe(h, 49u, 40u) == 2);
        s15->Tick(h);
        CHECK_FALSE(h.state.script_active);

        // Companion room talk flag.
        h.party_setup_failed = false;
        RunBeat(*s15, h, Area::MyriaStationRoom, 10u, 12u, 7, 1u);
        CHECK(h.HasFlag(kStoryFlagExt.myria_rei_room_visited));
    }

    // Trigger rect + NPC/item/flag + retail packed 5-byte trigger tests.
    {
        ScenarioHost h{};
        h.state.area_id = Id(Area::ParchShisu);
        h.leader_facing = 2u;
        h.leader_char_id = kStoryChar.momo;
        h.party_char_ids = {kStoryChar.momo, kStoryChar.garr};
        constexpr std::array<ScenarioTriggerRect, 1u> kRects{{
            {.area = Area::ParchShisu,
             .x_min = 4u,
             .y_min = 6u,
             .x_max = 8u,
             .y_max = 10u,
             .facing_mask = static_cast<u8>(1u << 2u),
             .required_facing = kTriggerFacingAny,
             .required_npc_id = 42u,
             .required_item_id = kStoryItem.vinegar,
             .required_item_cat = kStoryItem.cat_item,
             .required_item_count = 2u,
             .required_flag = StoryFlag::ShisuDishServed,
             .unless_flag = StoryFlag::ZigBoatCrossed,
             .required_leader_id = kStoryChar.momo,
             .required_party_member_id = kStoryChar.garr,
             .step = 7u,
             .sub_step = 2u,
             .result = 9,
             .require_interact = true},
        }};
        CHECK(h.ProbeTriggerRects({6u, 8u}, kRects) == -1);
        h.interact_pressed = true;
        h.active_npc_id = 42u;
        h.Flag(StoryFlag::ShisuDishServed);
        h.SetItemCount(kStoryItem.cat_item, kStoryItem.vinegar, 2u);
        CHECK(h.ProbeTriggerRects({6u, 8u}, kRects) == 9);
        CHECK(h.state.step == 7u);
        CHECK(h.state.sub_step == 2u);

        // Retail packed trigger: horizontal span and vertical span (0x80).
        constexpr std::array<u8, 10u> kPacked{{
            0x08u,
            0x32u,
            0x16u,
            0x07u,
            0x02u, // horizontal area 8, x 50..51, y 22, facing 7
            0x88u,
            0x09u,
            0x59u,
            0x88u,
            0x03u, // vertical area 136, x 9, y 89..91, any facing (8)
        }};
        h.state.area_id = 0x08u;
        CHECK(h.ProbeRetailPackedTriggers(kPacked, 2u, {51u, 22u}, 7u) == 0);
        CHECK(h.ProbeRetailPackedTriggers(kPacked, 2u, {51u, 22u}, 3u) == -1);
        h.state.area_id = 0x88u;
        CHECK(h.ProbeRetailPackedTriggers(kPacked, 2u, {9u, 91u}, 1u) == 1);
    }

    // Persistent state & 2D orthographic FX emission across all 5 retail scene effect overlays.
    {
        PersistentSceneEffects fx{};
        for (const SceneEffectKind kind :
             {SceneEffectKind::BandOrbit, SceneEffectKind::FanPortal, SceneEffectKind::OrbPortal,
              SceneEffectKind::GlowScan, SceneEffectKind::BeamPillar}) {
            fx.Clear();
            StartPersistentSceneEffect(fx, kind, 160.0f, 120.0f);
            CHECK(fx.AnyActive());
            bool saw_ortho = false;
            for (u32 frame = 0u; frame < 10u; ++frame) {
                StepPersistentSceneEffects(fx, 0u, nullptr);
                if (!fx.ortho_quads.empty() || !fx.ortho_tris.empty()) {
                    saw_ortho = true;
                    for (const auto& q : fx.ortho_quads) {
                        CHECK(q.layer >= kSceneFxOrthoLayerBackdrop);
                        CHECK(q.layer <= kSceneFxOrthoLayerUi);
                    }
                    for (const auto& t : fx.ortho_tris) {
                        CHECK(t.layer >= kSceneFxOrthoLayerBackdrop);
                        CHECK(t.layer <= kSceneFxOrthoLayerUi);
                    }
                }
            }
            CHECK(saw_ortho);
            CHECK(fx.AnyActive());
        }
        fx.Clear();
        CHECK_FALSE(fx.AnyActive());
    }
}

} // namespace
