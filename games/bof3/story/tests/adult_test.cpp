#include <bof3/story/adult/area_adult.hpp>
#include <bof3/story/adult/scena_adult.hpp>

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

constexpr u32 kAreaAdultDaunaMine = 108u;
constexpr u32 kAreaOgreRoad = 12u;
constexpr u32 kAreaGarrTemple = 13u;
constexpr u32 kAreaHiddenFactorySlug = 119u;
constexpr u32 kAreaYggdrasilWyndia = 122u;
constexpr u32 kAreaCliffGaist = 120u;
constexpr u32 kAreaSteelGrave = 127u;
constexpr u32 kAreaZigBoat = 131u;
constexpr u32 kAreaBlackShipAmmonite = 134u;
constexpr u32 kAreaDragnierElder = 144u;
constexpr u32 kAreaOasis = 150u;
constexpr u32 kAreaDesertManmo = 196u;
constexpr u32 kAreaMyriaChimera = 197u;
constexpr u32 kAreaEdenTeepo = 172u;
constexpr u32 kAreaDaunaMineEntrance = 23u;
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

    for (u32 id = kAdultScenarioMinId; id <= kAdultScenarioMaxId; ++id) {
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
    const auto* s08 = reg.Find(kScenarioIdAdultTimeskip);
    REQUIRE(s08 != nullptr);
    s08->on_init(host);
    host.state.area_id = kAreaAdultDaunaMine;
    CHECK(s08->probe_position(host, 51u, 39u) == 0);
    s08->on_frame(host);
    host.state.battle_busy = false;
    s08->on_frame(host);
    CHECK(host.TestFlag(kFlagAdultZombieDragonCleared));
    CHECK(emitter.PrimitiveCount() > 0u);

    host.state.area_id = kAreaOgreRoad;
    CHECK(s08->probe_position(host, 47u, 31u) == 1);
    s08->on_frame(host);
    s08->on_frame(host);
    CHECK(host.TestFlag(kFlagAdultReiReunited));

    host.state.area_id = kAreaGarrTemple;
    CHECK(s08->probe_position(host, 28u, 3u) == 2);
    s08->on_frame(host);
    CHECK(host.TestFlag(kFlagAdultGarrTempleCleared));
    CHECK(HasAction(host, ScenarioAction::Kind::AdvanceScenario, kScenarioIdHiddenFactory, true));

    // SCENA09: Hidden Factory Huge Slug + Yggdrasil.
    const auto* s09 = reg.Find(kScenarioIdHiddenFactory);
    s09->on_init(host);
    host.state.area_id = kAreaHiddenFactorySlug;
    CHECK(s09->probe_position(host, 18u, 14u) == 0);
    s09->on_frame(host);
    s09->on_frame(host);
    CHECK(host.TestFlag(kFlagHiddenFactoryCleared));
    host.state.area_id = kAreaYggdrasilWyndia;
    CHECK(s09->probe_position(host, 24u, 16u) == 1);
    s09->on_frame(host);
    CHECK(host.TestFlag(kFlagYggdrasilCommuneDone));

    // SCENA10: Cliff Gaist + Ship Parts Board (insufficient vs sufficient).
    const auto* s10 = reg.Find(kScenarioIdSeaAndGuild);
    s10->on_init(host);
    host.state.area_id = kAreaCliffGaist;
    CHECK(s10->probe_position(host, 20u, 12u) == 0);
    s10->on_frame(host);
    s10->on_frame(host);
    CHECK(host.TestFlag(kFlagGaistDefeated));
    host.state.area_id = kAreaSteelGrave;
    host.state.script_vars[0] = 2u;
    CHECK(s10->probe_position(host, 32u, 18u) == 1);
    s10->on_frame(host);
    CHECK_FALSE(host.TestFlag(kFlagShipPartsComplete));
    host.state.script_vars[0] = static_cast<u8>(kShipPartsSufficient);
    CHECK(s10->probe_position(host, 32u, 18u) == 1);
    s10->on_frame(host);
    CHECK(host.TestFlag(kFlagShipPartsComplete));

    // SCENA11: Shisu Dish + Zig Boat.
    const auto* s11 = reg.Find(kScenarioIdShisuVoyage);
    s11->on_init(host);
    host.state.area_id = kAreaIdShisuParch;
    CHECK(s11->probe_position(host, 14u, 10u) == 0);
    s11->on_frame(host);
    CHECK(host.TestFlag(kFlagShisuDishServed));
    host.state.area_id = kAreaZigBoat;
    CHECK(s11->probe_position(host, 16u, 20u) == 1);
    s11->on_frame(host);
    CHECK(host.TestFlag(kFlagZigBoatCrossed));

    // SCENA12: Black Ship Boost Counter + Ammonite.
    const auto* s12 = reg.Find(kScenarioIdBlackShip);
    s12->on_init(host);
    host.state.area_id = kAreaIdBlackShipBoost;
    CHECK(s12->probe_position(host, 22u, 12u) == 0);
    for (u32 i = 0u; i < kBoostLoopIterations; ++i) {
        s12->on_frame(host);
    }
    CHECK(host.TestFlag(kFlagBlackShipBoostCleared));
    host.state.area_id = kAreaBlackShipAmmonite;
    CHECK(s12->probe_position(host, 26u, 18u) == 1);
    s12->on_frame(host);
    s12->on_frame(host);
    CHECK(host.TestFlag(kFlagAmmoniteDefeated));

    // SCENA13: Container Yard + Dragnier Elder.
    const auto* s13 = reg.Find(kScenarioIdDragnier);
    s13->on_init(host);
    host.state.area_id = kAreaIdContainerYard;
    CHECK(s13->probe_position(host, 30u, 16u) == 0);
    s13->on_frame(host);
    CHECK(host.TestFlag(kFlagContainerYardCleared));
    host.state.area_id = kAreaDragnierElder;
    CHECK(s13->probe_position(host, 15u, 33u) == 1);
    s13->on_frame(host);
    s13->on_frame(host);
    CHECK(host.TestFlag(kFlagDragnierElderDefeated));

    // SCENA14: Oasis -> Desert Manmo -> Caer Xhan Lift -> Myria Station.
    const auto* s14 = reg.Find(kScenarioIdDesertCaerXhan);
    s14->on_init(host);
    host.state.area_id = kAreaOasis;
    CHECK(s14->probe_position(host, 24u, 23u) == 0);
    s14->on_frame(host);
    host.state.area_id = kAreaDesertManmo;
    CHECK(s14->probe_position(host, 22u, 16u) == 1);
    s14->on_frame(host);
    s14->on_frame(host);
    CHECK(host.TestFlag(kFlagDesertCrossed));
    host.state.area_id = kAreaIdCaerXhanLift;
    CHECK(s14->probe_position(host, 18u, 12u) == 2);
    s14->on_frame(host);
    CHECK(host.TestFlag(kFlagCaerXhanLiftCleared));
    CHECK(HasAction(host, ScenarioAction::Kind::AdvanceScenario, kScenarioIdMyriaStation, true));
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
        const auto* s15 = reg.Find(kScenarioIdMyriaStation);
        REQUIRE(s15 != nullptr);
        s15->on_init(host);
        host.state.area_id = kAreaIdMyriaStationRoom;
        CHECK(s15->probe_position(host, 49u, 40u) == 2);
        host.state.script_vars[0] = kMyriaChoiceAccept;
        s15->on_frame(host);
        CHECK(host.TestFlag(kFlagEndingBadAccepted));
        CHECK_FALSE(host.TestFlag(kFlagMyriaFinalDefeated));
        CHECK(emitter.ActivePaletteFadeCount() == 1u);
        CHECK(HasAction(host, ScenarioAction::Kind::FadeOut));
    }

    // Branch 2: Refuse Myria -> Final Boss -> Collapse Escape -> SCENA17 Good Ending & Credits -> Clear Save -> NG+.
    {
        PsxPrimEmitter emitter;
        ScenarioHost host{};
        host.prim_emitter = &emitter;
        const auto* s15 = reg.Find(kScenarioIdMyriaStation);
        s15->on_init(host);

        // Chimera + Teepo prerequisites.
        host.state.area_id = kAreaMyriaChimera;
        CHECK(s15->probe_position(host, 20u, 18u) == 0);
        s15->on_frame(host);
        s15->on_frame(host);
        CHECK(host.TestFlag(kFlagMyriaChimeraDefeated));

        host.state.area_id = kAreaEdenTeepo;
        CHECK(s15->probe_position(host, 24u, 14u) == 1);
        s15->on_frame(host);
        s15->on_frame(host);
        CHECK(host.TestFlag(kFlagMyriaTeepoDefeated));

        // Refuse Myria -> Final Boss battle -> victory -> collapse escape -> Advance SCENA17.
        host.state.area_id = kAreaIdMyriaStationRoom;
        CHECK(s15->probe_position(host, 49u, 40u) == 2);
        host.state.script_vars[0] = kMyriaChoiceRefuse;
        s15->on_frame(host);
        s15->on_frame(host);
        CHECK(host.TestFlag(kFlagMyriaFinalDefeated));
        for (u32 i = 0u; i < kCollapseFrames; ++i) {
            s15->on_frame(host);
        }
        CHECK(host.TestFlag(kFlagMyriaEscapeComplete));
        CHECK(HasAction(host, ScenarioAction::Kind::AdvanceScenario, kScenarioIdEndingCredits, true));

        // SCENA17: Good Ending flyover -> Credits -> Clear Save (flag 146, reset 9..22, Dragnier Surface).
        const auto* s17 = reg.Find(kScenarioIdEndingCredits);
        s17->on_init(host);
        host.state.script_vars[0] = static_cast<u8>(kSampleCreditsLines);
        host.SetFlag(kSampleResetFlagA, true);
        host.SetFlag(kSampleResetFlagB, true);
        for (u32 i = 0u; i < kFlyoverFrames; ++i) {
            s17->on_frame(host);
        }
        CHECK(host.TestFlag(kFlagEndingGoodComplete));
        for (u32 i = 0u; i < kSampleCreditsLines; ++i) {
            s17->on_frame(host);
        }
        CHECK(host.TestFlag(kFlagCreditsRollComplete));
        s17->on_frame(host);
        CHECK(host.TestFlag(kFlagClearSaveComplete));
        CHECK_FALSE(host.TestFlag(kSampleResetFlagA));
        CHECK_FALSE(host.TestFlag(kSampleResetFlagB));
        s17->on_frame(host);
        CHECK(HasAction(host, ScenarioAction::Kind::AdvanceScenario, kScenarioIdNewGamePlus, true));

        // Dedicated pixel-accurate retail Staff Roll Credits helper.
        EndingCreditsState credits{.total_lines = kSampleCreditsLines};
        emitter.BeginFrame();
        u32 ticks = 0u;
        while (!StepEndingCredits(credits, &emitter)) {
            ++ticks;
        }
        CHECK(credits.finished);
        CHECK(credits.line_index == kSampleCreditsLines);
        CHECK(ticks == (kSampleCreditsLines * kCreditsLineHeightPx) - 1u);
        CHECK(emitter.PrimitiveCount() > 0u);

        // SCENA16 palette restore, SCENA18 rematch, SCENA19 PADR1 + NewGame+ carry-over.
        const auto* s16 = reg.Find(kScenarioIdAdultTransition);
        s16->on_init(host);
        CHECK(s16->probe_position(host, 10u, 10u) == 0);
        s16->on_frame(host);

        const auto* s18 = reg.Find(kScenarioIdPostGameRematch);
        s18->on_init(host);
        host.state.area_id = kAreaIdMyriaStationRoom;
        CHECK(s18->probe_position(host, 49u, 40u) == 0);
        s18->on_frame(host);
        s18->on_frame(host);

        const auto* s19 = reg.Find(kScenarioIdNewGamePlus);
        s19->on_init(host);
        host.state.area_id = kClearSaveSpawnArea;
        host.state.pressed_mask = kPadR1Trigger;
        CHECK(s19->probe_position(host, 15u, 33u) == kProbeNgPlus);
        s19->on_frame(host);
        CHECK(host.TestFlag(kFlagNewGamePlusArmed));

        const NewGamePlusResult ngp = BuildNewGamePlusCarryover(host, {
                                                                          .clear_count = 1u,
                                                                          .zenny = kSampleZenny,
                                                                          .unlocked_gene_mask = kSampleGeneMask,
                                                                          .unlocked_master_mask = kSampleMasterMask,
                                                                      });
        CHECK(ngp.start_scenario_id == kScenarioIdDaunaMine);
        CHECK(ngp.start_area_id == kAreaDaunaMineEntrance);
        CHECK(ngp.clear_count == 2u);
        CHECK(ngp.zenny == kSampleZenny);
        CHECK(ngp.unlocked_gene_mask == kSampleGeneMask);
        CHECK(ngp.unlocked_master_mask == kSampleMasterMask);
        CHECK(ngp.clear_flag_set);
        CHECK(host.TestFlag(kFlagClearSaveComplete));
        CHECK_FALSE(host.TestFlag(kFlagMyriaFinalDefeated));
        CHECK_FALSE(host.TestFlag(kFlagDesertCrossed));
    }
}

TEST_CASE("RegisterAdultAreas registers all 85 area116..area200 handlers with shared helpers and PsxPrimEmitter") {
    ProgramRegistry<AreaProgram> reg;
    RegisterAdultAreas(reg);
    CHECK(reg.Count() == kAdultAreaCount);

    for (const u32 id : {kAdultAreaMinId, kAreaIdShisuParch, kAreaIdDesertOfDeath, kAdultAreaMaxId}) {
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
    CHECK(reg.Find(kAreaIdShisuParch)->display_name == "Parch");
    CHECK(reg.Find(kAreaIdContainerYard)->display_name == "Container Yard");
    CHECK(reg.Find(kAreaIdCaerXhanLift)->display_name == "Caer Xhan Lift Area");
    CHECK(reg.Find(kAreaIdMyriaStationRoom)->display_name == "Myria Station Myria Room");
    CHECK(reg.Find(kAreaIdDesertOfDeath)->display_name == "Desert of Death Map");
    CHECK(reg.Find(kAreaIdEndGameSave)->display_name == "End Game Save");
    CHECK(reg.Find(kAreaIdEndGameEpilogue)->display_name == "End Game Epilogue");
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
    Area130EmitParchSpinFx(perfect, &emitter);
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
    CHECK(ClassifyDesertSky(kDesertOverlayDawnTick) == DesertSkyPhase::Dawn);
    CHECK(ClassifyDesertSky(kDesertOverlayDayTick) == DesertSkyPhase::Day);
    CHECK(ClassifyDesertSky(kDesertOverlayDuskTick) == DesertSkyPhase::Dusk);

    DesertNavState nav{};
    nav.camera_yaw = kDesertNorthStarAngle;
    const DesertStarCompass north_view = ComputeDesertCompass(nav);
    CHECK(north_view.north_star.visible);
    CHECK(north_view.north_star.screen_x == kCompassCenterX);
    CHECK(north_view.evening_star.visible);
    CHECK_FALSE(north_view.fake_star.visible);

    // Night step drains 1 water and emits star quads.
    PsxPrimEmitter emitter;
    StepDesertNavigation(nav, -1, -1, kDesertStepClockDelta, &emitter);
    CHECK(nav.water == kDesertOverlayInitialWater - kDesertOverlayNightWaterDrain);
    CHECK(emitter.PrimitiveCount() > 0u);

    // Day step drains 3 water and emits no night stars.
    emitter.BeginFrame();
    nav.clock = kDesertOverlayDayTick;
    const u16 before_day = nav.water;
    StepDesertNavigation(nav, 0, -1, kDesertStepClockDelta, &emitter);
    CHECK(nav.water == before_day - kDesertOverlayDayWaterDrain);
    CHECK(emitter.PrimitiveCount() == 0u);

    // Dehydration triggers fatigue and HP drain when water reaches 0.
    nav.water = 1u;
    StepDesertNavigation(nav, 0, 0, kDesertStepClockDelta, &emitter);
    CHECK(nav.water == 0u);
    CHECK(nav.fatigue_hits == 1u);
    CHECK(nav.hp_drain_ticks == 1u);

    // Reaching Manmo trigger box (X in [22, 23], Y <= 16) arms Manmo encounter.
    nav.cell_x = kDesertOverlayManmoMinX;
    nav.cell_y = kDesertOverlayManmoMaxY;
    StepDesertNavigation(nav, 0, 0, kDesertOverlayDayLength, &emitter);
    CHECK(nav.manmo_triggered);
    CHECK(nav.days_elapsed >= 1u);
}

} // namespace
