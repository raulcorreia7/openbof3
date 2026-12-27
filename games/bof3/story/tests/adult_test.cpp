#include <bof3/story/areas/area.hpp>
#include <bof3/story/scenarios/scenario.hpp>

#include <algorithm>
#include <array>
#include <doctest/doctest.h>
#include <format>

namespace {

using namespace bof3;
using namespace bof3::story;

constexpr u32 kSampleZenny = 45000u;
constexpr u32 kSampleGeneMask = 0x3FFFFu;
constexpr u32 kSampleMasterMask = 0x0FFFu;
constexpr u32 kSampleCreditsLines = 4u;
constexpr u32 kBoostLoopIterations = 12u;
constexpr u32 kShipPartsSufficient = 5u;
constexpr u32 kPadR1Trigger = 0x0800u;
constexpr u32 kCollapseFrames = 3u;
constexpr u32 kFlyoverFrames = 5u;
constexpr u16 kDesertStepClockDelta = 16u;

constexpr u32 kSampleResetFlagA = 10u;
constexpr u32 kSampleResetFlagB = 22u;
constexpr i32 kCompassCenterX = 160;
constexpr i32 kProbeNgPlus = 3;

[[nodiscard]] bool HasAction(const ScenarioHost& host, ScenarioAction::Kind kind, u32 param_a = 0u,
                             bool check_param_a = false) noexcept {
    return std::ranges::any_of(host.actions, [&](const ScenarioAction& action) {
        return action.kind == kind && (!check_param_a || action.param_a == param_a);
    });
}

TEST_CASE("RegisterAdultScenarios registers all 12 SCENA08..SCENA19 programs with full non-null callbacks") {
    ProgramRegistry<ScenarioProgram> reg;
    RegisterAdultScenarios(reg);
    CHECK(reg.Count() == kAdultScenarioCount);

    for (u32 id = Id(Chapter::AdultTimeskip); id <= Id(Chapter::NewGamePlus); ++id) {
        const auto name = std::format("scena{:02}", id);
        const auto* prog = reg.Find(id);
        REQUIRE(prog != nullptr);
        CHECK(reg.FindByName(name) == prog);
        CHECK(prog->scenario_id == id);
        CHECK(prog->on_init != nullptr);
        CHECK(prog->on_frame != nullptr);
        CHECK(prog->probe_position != nullptr);
        CHECK(prog->dispatch_state != nullptr);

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

TEST_CASE("Adult campaign SCENA08..SCENA14 progression covers timeskip, factory, Gaist, Shisu, Black Ship, Dragnier, "
          "and Caer Xhan") {
    ProgramRegistry<ScenarioProgram> reg;
    RegisterAdultScenarios(reg);

    PsxPrimEmitter emitter;
    ScenarioHost host{};
    host.prim_emitter = &emitter;

    // SCENA08: Zombie Dragon -> Ogre Road Rei -> Garr's Temple -> Advance SCENA09.
    const auto* s08 = reg.Find(Chapter::AdultTimeskip);
    REQUIRE(s08 != nullptr);
    s08->on_init(host);
    host.state.area_id = Id(Area::DaunaMineAdult);
    CHECK(s08->probe_position(host, 51u, 39u) == 0);
    s08->on_frame(host);
    host.state.battle_busy = false;
    s08->on_frame(host);
    CHECK(host.HasFlag(StoryFlag::AdultZombieDragonCleared));
    CHECK(emitter.PrimitiveCount() > 0u);

    host.state.area_id = Id(Area::OgreRoad);
    CHECK(s08->probe_position(host, 47u, 31u) == 1);
    s08->on_frame(host);
    s08->on_frame(host);
    CHECK(host.HasFlag(StoryFlag::AdultReiReunited));

    host.state.area_id = Id(Area::GarrTemple);
    CHECK(s08->probe_position(host, 28u, 3u) == 2);
    s08->on_frame(host);
    CHECK(host.HasFlag(StoryFlag::AdultGarrTempleCleared));
    CHECK(HasAction(host, ScenarioAction::Kind::AdvanceScenario, Id(Chapter::HiddenFactory), true));

    // SCENA09: Hidden Factory Huge Slug + Yggdrasil.
    const auto* s09 = reg.Find(Chapter::HiddenFactory);
    s09->on_init(host);
    host.state.area_id = Id(Area::HiddenFactorySlug);
    CHECK(s09->probe_position(host, 18u, 14u) == 0);
    s09->on_frame(host);
    s09->on_frame(host);
    CHECK(host.HasFlag(StoryFlag::HiddenFactoryCleared));
    host.state.area_id = Id(Area::YggdrasilWyndia);
    CHECK(s09->probe_position(host, 24u, 16u) == 1);
    s09->on_frame(host);
    CHECK(host.HasFlag(StoryFlag::YggdrasilCommuneDone));

    // SCENA10: Cliff Gaist + Ship Parts Board (insufficient vs sufficient).
    const auto* s10 = reg.Find(Chapter::SeaAndGuild);
    s10->on_init(host);
    host.state.area_id = Id(Area::CliffGaist);
    CHECK(s10->probe_position(host, 20u, 12u) == 0);
    s10->on_frame(host);
    s10->on_frame(host);
    CHECK(host.HasFlag(StoryFlag::GaistDefeated));
    host.state.area_id = Id(Area::SteelGrave);
    host.state.script_vars[0] = 2u;
    CHECK(s10->probe_position(host, 32u, 18u) == 1);
    s10->on_frame(host);
    CHECK_FALSE(host.HasFlag(StoryFlag::ShipPartsComplete));
    host.state.script_vars[0] = static_cast<u8>(kShipPartsSufficient);
    CHECK(s10->probe_position(host, 32u, 18u) == 1);
    s10->on_frame(host);
    CHECK(host.HasFlag(StoryFlag::ShipPartsComplete));

    // SCENA11: Shisu Dish + Zig Boat.
    const auto* s11 = reg.Find(Chapter::ShisuVoyage);
    s11->on_init(host);
    host.state.area_id = Id(Area::ParchShisu);
    CHECK(s11->probe_position(host, 14u, 10u) == 0);
    s11->on_frame(host);
    CHECK(host.HasFlag(StoryFlag::ShisuDishServed));
    host.state.area_id = Id(Area::ZigBoat);
    CHECK(s11->probe_position(host, 16u, 20u) == 1);
    s11->on_frame(host);
    CHECK(host.HasFlag(StoryFlag::ZigBoatCrossed));

    // SCENA12: Black Ship Boost Counter + Ammonite.
    const auto* s12 = reg.Find(Chapter::BlackShip);
    s12->on_init(host);
    host.state.area_id = Id(Area::BlackShipBoost);
    CHECK(s12->probe_position(host, 22u, 12u) == 0);
    for (u32 i = 0u; i < kBoostLoopIterations; ++i) {
        s12->on_frame(host);
    }
    CHECK(host.HasFlag(StoryFlag::BlackShipBoostCleared));
    host.state.area_id = Id(Area::BlackShipAmmonite);
    CHECK(s12->probe_position(host, 26u, 18u) == 1);
    s12->on_frame(host);
    s12->on_frame(host);
    CHECK(host.HasFlag(StoryFlag::AmmoniteDefeated));

    // SCENA13: Container Yard + Dragnier Elder.
    const auto* s13 = reg.Find(Chapter::Dragnier);
    s13->on_init(host);
    host.state.area_id = Id(Area::ContainerYard);
    CHECK(s13->probe_position(host, 30u, 16u) == 0);
    s13->on_frame(host);
    CHECK(host.HasFlag(StoryFlag::ContainerYardCleared));
    host.state.area_id = Id(Area::DragnierElder);
    CHECK(s13->probe_position(host, 15u, 33u) == 1);
    s13->on_frame(host);
    s13->on_frame(host);
    CHECK(host.HasFlag(StoryFlag::DragnierElderDefeated));

    // SCENA14: Oasis -> Desert Manmo -> Caer Xhan Lift -> Myria Station.
    const auto* s14 = reg.Find(Chapter::DesertCaerXhan);
    s14->on_init(host);
    host.state.area_id = Id(Area::Oasis);
    CHECK(s14->probe_position(host, 24u, 23u) == 0);
    s14->on_frame(host);
    host.state.area_id = Id(Area::DesertManmo);
    CHECK(s14->probe_position(host, 22u, 16u) == 1);
    s14->on_frame(host);
    s14->on_frame(host);
    CHECK(host.HasFlag(StoryFlag::DesertCrossed));
    host.state.area_id = Id(Area::CaerXhanLift);
    CHECK(s14->probe_position(host, 18u, 12u) == 2);
    s14->on_frame(host);
    CHECK(host.HasFlag(StoryFlag::CaerXhanLiftCleared));
    CHECK(HasAction(host, ScenarioAction::Kind::AdvanceScenario, Id(Chapter::MyriaStation), true));
}

TEST_CASE("SCENA15..SCENA19 cover both endings (Accept Bad Ending / Refuse Good Ending), Staff Roll Credits, Clear "
          "Save, and NewGame+") {
    ProgramRegistry<ScenarioProgram> reg;
    RegisterAdultScenarios(reg);

    // Branch 1: Accept Myria (Bad Ending) with grayscale palette fade.
    {
        PsxPrimEmitter emitter;
        ScenarioHost host{};
        host.prim_emitter = &emitter;
        const auto* s15 = reg.Find(Chapter::MyriaStation);
        REQUIRE(s15 != nullptr);
        s15->on_init(host);
        host.state.area_id = Id(Area::MyriaStationRoom);
        CHECK(s15->probe_position(host, 49u, 40u) == 2);
        host.state.script_vars[0] = Id(MyriaEndingChoice::Accept);
        s15->on_frame(host);
        CHECK(host.HasFlag(StoryFlag::EndingBadAccepted));
        CHECK_FALSE(host.HasFlag(StoryFlag::MyriaFinalDefeated));
        CHECK(emitter.ActivePaletteFadeCount() == 1u);
        CHECK(HasAction(host, ScenarioAction::Kind::FadeOut));
    }

    // Branch 2: Refuse Myria -> Final Boss -> Collapse Escape -> SCENA17 Good Ending & Credits -> Clear Save -> NG+.
    {
        PsxPrimEmitter emitter;
        ScenarioHost host{};
        host.prim_emitter = &emitter;
        const auto* s15 = reg.Find(Chapter::MyriaStation);
        s15->on_init(host);

        // Chimera + Teepo prerequisites.
        host.state.area_id = Id(Area::MyriaChimera);
        CHECK(s15->probe_position(host, 20u, 18u) == 0);
        s15->on_frame(host);
        s15->on_frame(host);
        CHECK(host.HasFlag(StoryFlag::MyriaChimeraDefeated));

        host.state.area_id = Id(Area::EdenTeepo);
        CHECK(s15->probe_position(host, 24u, 14u) == 1);
        s15->on_frame(host);
        s15->on_frame(host);
        CHECK(host.HasFlag(StoryFlag::MyriaTeepoDefeated));

        // Refuse Myria -> Final Boss battle -> victory -> collapse escape -> Advance SCENA17.
        host.state.area_id = Id(Area::MyriaStationRoom);
        CHECK(s15->probe_position(host, 49u, 40u) == 2);
        host.state.script_vars[0] = Id(MyriaEndingChoice::Refuse);
        s15->on_frame(host);
        s15->on_frame(host);
        CHECK(host.HasFlag(StoryFlag::MyriaFinalDefeated));
        for (u32 i = 0u; i < kCollapseFrames; ++i) {
            s15->on_frame(host);
        }
        CHECK(host.HasFlag(StoryFlag::MyriaEscapeComplete));
        CHECK(HasAction(host, ScenarioAction::Kind::AdvanceScenario, Id(Chapter::EndingCredits), true));

        // SCENA17: Good Ending flyover -> Credits -> Clear Save (flag 146, reset 9..22, Dragnier Surface).
        const auto* s17 = reg.Find(Chapter::EndingCredits);
        s17->on_init(host);
        host.state.script_vars[0] = static_cast<u8>(kSampleCreditsLines);
        host.SetFlag(kSampleResetFlagA, true);
        host.SetFlag(kSampleResetFlagB, true);
        for (u32 i = 0u; i < kFlyoverFrames; ++i) {
            s17->on_frame(host);
        }
        CHECK(host.HasFlag(StoryFlag::EndingGoodComplete));
        for (u32 i = 0u; i < kSampleCreditsLines; ++i) {
            s17->on_frame(host);
        }
        CHECK(host.HasFlag(StoryFlag::CreditsRollComplete));
        s17->on_frame(host);
        CHECK(host.HasFlag(StoryFlag::ClearSaveComplete));
        CHECK_FALSE(host.TestFlag(kSampleResetFlagA));
        CHECK_FALSE(host.TestFlag(kSampleResetFlagB));
        s17->on_frame(host);
        CHECK(HasAction(host, ScenarioAction::Kind::AdvanceScenario, Id(Chapter::NewGamePlus), true));

        // Dedicated pixel-accurate retail Staff Roll Credits helper.
        EndingCreditsState credits{.total_lines = kSampleCreditsLines};
        emitter.BeginFrame();
        u32 ticks = 0u;
        while (!StepEndingCredits(credits, &emitter)) {
            ++ticks;
        }
        CHECK(credits.finished);
        CHECK(credits.line_index == kSampleCreditsLines);
        CHECK(ticks == (kSampleCreditsLines * kCreditsLayout.line_height_px) - 1u);
        CHECK(emitter.PrimitiveCount() > 0u);

        // SCENA16 palette restore, SCENA18 rematch, SCENA19 PADR1 + NewGame+ carry-over.
        const auto* s16 = reg.Find(Chapter::AdultTransition);
        s16->on_init(host);
        CHECK(s16->probe_position(host, 10u, 10u) == 0);
        s16->on_frame(host);

        const auto* s18 = reg.Find(Chapter::PostGameRematch);
        s18->on_init(host);
        host.state.area_id = Id(Area::MyriaStationRoom);
        CHECK(s18->probe_position(host, 49u, 40u) == 0);
        s18->on_frame(host);
        s18->on_frame(host);

        const auto* s19 = reg.Find(Chapter::NewGamePlus);
        s19->on_init(host);
        host.state.area_id = Id(kClearSave.spawn.area);
        host.state.pressed_mask = kPadR1Trigger;
        CHECK(s19->probe_position(host, 15u, 33u) == kProbeNgPlus);
        s19->on_frame(host);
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
}

TEST_CASE("RegisterAdultAreas registers all 85 area116..area200 handlers with shared helpers and PsxPrimEmitter") {
    ProgramRegistry<AreaProgram> reg;
    RegisterAdultAreas(reg);
    CHECK(reg.Count() == kAdultAreaCount);

    for (const u32 id : {kAdultAreaMinId, Id(Area::ParchShisu), Id(Area::DesertOfDeath), kAdultAreaMaxId}) {
        const auto name = std::format("area{:03}", id);
        const auto* area = reg.Find(id);
        REQUIRE(area != nullptr);
        CHECK(reg.FindByName(name) == area);
        CHECK(area->area_id == id);
        CHECK_FALSE(area->display_name.empty());
        CHECK(area->on_enter != nullptr);
        CHECK(area->on_tick != nullptr);
        CHECK(area->on_area_script != nullptr);

        PsxPrimEmitter emitter;
        AreaScriptContext ctx{};
        ctx.area_id = id;
        ctx.prim_emitter = &emitter;
        area->on_enter(ctx);
        area->on_tick(ctx);
        (void)area->on_area_script(ctx, 1u);
        CHECK(ctx.frame_count == 1u);
        CHECK_FALSE(ctx.triggered_events.empty());
    }

    // Verify landmark display names and palette overrides.
    CHECK(reg.Find(Area::ParchShisu)->display_name == "Parch");
    CHECK(reg.Find(Area::ContainerYard)->display_name == "Container Yard");
    CHECK(reg.Find(Area::CaerXhanLift)->display_name == "Caer Xhan Lift Area");
    CHECK(reg.Find(Area::MyriaStationRoom)->display_name == "Myria Station Myria Room");
    CHECK(reg.Find(Area::DesertOfDeath)->display_name == "Desert of Death Map");
    CHECK(reg.Find(Area::EndGameSave)->display_name == "End Game Save");
    CHECK(reg.Find(Area::EndGameEpilogue)->display_name == "End Game Epilogue");
}

TEST_CASE("area130 Shisu cooking/herb mini-arc evaluates ingredients and emits Parch spin/ring primitives") {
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
}

TEST_CASE("area189 Desert of Death star compass, day/night clock, water drain, and Manmo trigger match retail") {
    CHECK(ClassifyDesertSky(0u) == DesertSkyPhase::Night);
    CHECK(ClassifyDesertSky(kDesert.dawn_tick) == DesertSkyPhase::Dawn);
    CHECK(ClassifyDesertSky(kDesert.day_tick) == DesertSkyPhase::Day);
    CHECK(ClassifyDesertSky(kDesert.dusk_tick) == DesertSkyPhase::Dusk);

    DesertNavState nav{};
    nav.camera_yaw = kDesert.north_star_angle;
    const DesertStarCompass north_view = ComputeDesertCompass(nav);
    CHECK(north_view.north_star.visible);
    CHECK(north_view.north_star.screen_x == kCompassCenterX);
    CHECK(north_view.evening_star.visible);
    CHECK_FALSE(north_view.fake_star.visible);

    // Night step drains 1 water and emits star quads.
    PsxPrimEmitter emitter;
    StepDesertNavigation(nav, -1, -1, kDesertStepClockDelta, &emitter);
    CHECK(nav.water == kDesert.initial_water - kDesert.night_water_drain);
    CHECK(emitter.PrimitiveCount() > 0u);

    // Day step drains 3 water and emits no night stars.
    emitter.BeginFrame();
    nav.clock = kDesert.day_tick;
    const u16 before_day = nav.water;
    StepDesertNavigation(nav, 0, -1, kDesertStepClockDelta, &emitter);
    CHECK(nav.water == before_day - kDesert.day_water_drain);
    CHECK(emitter.PrimitiveCount() == 0u);

    // Dehydration triggers fatigue and HP drain when water reaches 0.
    nav.water = 1u;
    StepDesertNavigation(nav, 0, 0, kDesertStepClockDelta, &emitter);
    CHECK(nav.water == 0u);
    CHECK(nav.fatigue_hits == 1u);
    CHECK(nav.hp_drain_ticks == 1u);

    // Reaching Manmo trigger box (X in [22, 23], Y <= 16) arms Manmo encounter.
    nav.cell_x = kDesert.manmo_min_x;
    nav.cell_y = kDesert.manmo_max_y;
    StepDesertNavigation(nav, 0, 0, kDesert.day_length, &emitter);
    CHECK(nav.manmo_triggered);
    CHECK(nav.days_elapsed >= 1u);
}

} // namespace
