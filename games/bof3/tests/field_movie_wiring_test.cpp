#include <bof3/systems/stats.hpp>

#include "area_transition.hpp"
#include "field_controller.hpp"
#include "field_party_chain.hpp"
#include "movie_controller.hpp"

#include <cmath>
#include <doctest/doctest.h>
#include <format>

namespace {

using namespace bof3;

entt::entity SpawnPartyMember(entt::registry& reg, systems::PartyRoster& roster, i64 hp, i64 max_hp, i64 ap,
                              i64 max_ap) {
    const entt::entity e = reg.create();
    systems::BaseAttributes base{};
    base.max_hp = max_hp;
    base.max_ap = max_ap;
    reg.emplace<systems::BaseAttributes>(e, base);
    reg.emplace<systems::Vitals>(e, systems::Vitals{hp, ap, 0.0, systems::kDefaultAtbThreshold});
    (void)systems::AddPartyMember(roster, e, true);
    return e;
}

FieldMap MakeFlatArea(StrView id, u32 width, u32 height) {
    FieldMap area{};
    area.area_id = Str(id);
    area.display_name = Str(id);
    area.width = width;
    area.height = height;
    area.initial_chapter = 0u;
    return area;
}

} // namespace

TEST_CASE("FieldPartyChain tracks uncapped follower breadcrumb trail and ActorMotion") {
    FieldPartyChain chain;
    constexpr usize kPartySize = 6u;
    chain.SyncPartySize(kPartySize, Vec2{1.0f, 1.0f}, 0.0f, 0u);
    REQUIRE(chain.Members().size() == kPartySize);

    for (u32 i = 1u; i <= 32u; ++i) {
        chain.RecordLeaderMove(Vec2{1.0f + static_cast<f32>(i) * 0.25f, 1.0f}, 0.0f, 0u, 1.0f);
    }

    CHECK(chain.Members()[0].position.x == doctest::Approx(9.0f));
    for (usize i = 1u; i < kPartySize; ++i) {
        const f32 expected_x = 9.0f - static_cast<f32>(i);
        CHECK(chain.Members()[i].position.x == doctest::Approx(expected_x).epsilon(0.05f));
        CHECK(chain.Members()[i].position.y == doctest::Approx(1.0f).epsilon(0.05f));
    }

    const ActorMotion::Point snapped =
        chain.ApplyQuantizedVelocity(ActorMotion::Point{0x00014000, 0x00012000}, 0x9000, 0);
    CHECK(snapped.x == 0x00018000);
    CHECK(snapped.y == 0x00010000);

    chain.ResetLeaderMotion();
    CHECK(chain.LeaderMotionState().self.scale_x == ActorMotion::kFullScaleFixed);
    CHECK(chain.LeaderMotionState().current.callback_index == ActorMotion::kNoCallbackIndex);
}

TEST_CASE("FieldPartyChain executes leader switch across 6 party members") {
    entt::registry reg;
    systems::PartyRoster roster;
    constexpr usize kPartySize = 6u;
    for (usize i = 0u; i < kPartySize; ++i) {
        (void)SpawnPartyMember(reg, roster, 100, 100, 20, 20);
    }
    const entt::entity original_leader = roster.active_members[0];
    const entt::entity target_member = roster.active_members[4];

    FieldPartyChain chain;
    chain.SyncPartySize(kPartySize, Vec2{8.0f, 8.0f}, 0.0f, 2u);
    CHECK_FALSE(chain.RequestLeaderSwitch(roster, 0u));
    CHECK_FALSE(chain.RequestLeaderSwitch(roster, static_cast<u32>(kPartySize)));
    REQUIRE(chain.RequestLeaderSwitch(roster, 4u));
    CHECK(chain.Mode() == FieldPartyMode::LeaderSwitch);

    FieldCamera camera{};
    camera.target = {8.0f, 0.0f, 8.0f};
    const FieldMap area = MakeFlatArea("area024", 20u, 20u);

    u32 guard = 0u;
    while (chain.Mode() == FieldPartyMode::LeaderSwitch && guard < 32u) {
        (void)chain.TickLeaderSwitch(roster, camera, &area);
        ++guard;
    }
    CHECK(guard < 32u);
    CHECK(chain.Mode() == FieldPartyMode::Walk);
    CHECK(roster.active_members[0] == target_member);
    CHECK(roster.active_members[4] == original_leader);
    CHECK(roster.leader == target_member);
    CHECK(chain.Members().size() == kPartySize);
}

TEST_CASE("FieldPartyChain drives ladder climb mode and CellWalk jump-off") {
    FieldPartyChain chain;
    constexpr usize kPartySize = 6u;
    chain.SyncPartySize(kPartySize, Vec2{4.0f, 4.0f}, 0.0f, 0u);
    chain.BeginLadderClimb(0, 64, 0, 8, Vec2{4.0f, 4.0f});
    CHECK(chain.Mode() == FieldPartyMode::LadderClimb);
    CHECK(chain.LadderState().step == party_ladder::ClimbStep::Grab);

    CHECK(chain.TickLadderClimb(party_ladder::ClimbInput::None) == FieldPartyMode::LadderClimb);
    CHECK(chain.LadderState().step == party_ladder::ClimbStep::Mount);
    CHECK(chain.TickLadderClimb(party_ladder::ClimbInput::None) == FieldPartyMode::LadderClimb);
    CHECK(chain.LadderState().step == party_ladder::ClimbStep::Ladder);

    for (u32 i = 0u; i < 4u; ++i) {
        (void)chain.TickLadderClimb(party_ladder::ClimbInput::Up);
    }
    CHECK(chain.LadderState().step == party_ladder::ClimbStep::Dismount);
    CHECK(chain.TickLadderClimb(party_ladder::ClimbInput::None) == FieldPartyMode::Walk);
    CHECK(chain.LadderState().height == 64);

    // Jump-off uses CellWalk::spin gravity until landing at bottom_height.
    chain.BeginLadderClimb(0, 128, 64, 8, Vec2{4.0f, 4.0f});
    (void)chain.TickLadderClimb(party_ladder::ClimbInput::None);
    (void)chain.TickLadderClimb(party_ladder::ClimbInput::None);
    CHECK(chain.TickLadderClimb(party_ladder::ClimbInput::JumpOff) == FieldPartyMode::JumpingOff);
    u32 fall_ticks = 0u;
    while (chain.Mode() == FieldPartyMode::JumpingOff && fall_ticks < 64u) {
        (void)chain.TickLadderClimb(party_ladder::ClimbInput::None);
        ++fall_ticks;
    }
    CHECK(chain.Mode() == FieldPartyMode::Walk);
    CHECK(fall_ticks > 0u);
    CHECK(fall_ticks < 64u);
}

TEST_CASE("FieldPartyChain step regen matches 25/800 HP and 20/550 AP rates across uncapped party") {
    CHECK(kFieldRegenBaseHpRate == 25u);
    CHECK(kFieldRegenBaseHpFlat == 800u);
    CHECK(kFieldRegenBaseApRate == 20u);
    CHECK(kFieldRegenBaseApFlat == 550u);

    entt::registry reg;
    systems::PartyRoster roster;
    constexpr usize kPartySize = 6u;
    for (usize i = 0u; i < kPartySize; ++i) {
        const i64 hp = (i == 5u) ? 0 : 100; // Slot 5 is KO'd and must be skipped.
        (void)SpawnPartyMember(reg, roster, hp, 400, 10, 100);
    }

    FieldPartyChain chain;
    chain.SyncPartySize(kPartySize, Vec2{2.0f, 2.0f}, 0.0f, 0u);
    // Opt-in default is Off.
    CHECK(chain.ApplyStepRegen(reg, roster) == 0u);
    CHECK(reg.get<systems::Vitals>(roster.active_members[0]).hp == 100);

    // Medium = 100%.
    // HP step_fp = (400 * 25 + 800) * 100 / 100 = 10800 -> +1 HP, rem 800.
    // AP step_fp = (100 * 20 + 550) * 100 / 100 = 2550 -> +0 AP, rem 2550; after 4 steps -> +1 AP, rem 200.
    chain.SetRegenConfig({.mode = FieldRegenMode::Medium, .custom_percent = 0});
    CHECK(chain.ApplyStepRegen(reg, roster) == 5u);
    CHECK(reg.get<systems::Vitals>(roster.active_members[0]).hp == 101);
    CHECK(reg.get<systems::Vitals>(roster.active_members[0]).ap == 10);
    CHECK(reg.get<systems::Vitals>(roster.active_members[5]).hp == 0);

    for (u32 step = 0u; step < 3u; ++step) {
        (void)chain.ApplyStepRegen(reg, roster);
    }
    CHECK(reg.get<systems::Vitals>(roster.active_members[0]).hp == 104);
    CHECK(reg.get<systems::Vitals>(roster.active_members[0]).ap == 11);
    CHECK(reg.get<systems::Vitals>(roster.active_members[4]).ap == 11);

    // Negative custom percent drains HP (floor 1) and AP (floor 0) and clears accumulators on sign flip.
    chain.SetRegenConfig({.mode = FieldRegenMode::Custom, .custom_percent = -1000});
    for (u32 step = 0u; step < 50u; ++step) {
        (void)chain.ApplyStepRegen(reg, roster);
    }
    CHECK(reg.get<systems::Vitals>(roster.active_members[0]).hp == 1);
    CHECK(reg.get<systems::Vitals>(roster.active_members[0]).ap == 0);
}

TEST_CASE("MovieController handles playing, skipping, completing, and unmounted unavailable streams") {
    MovieController movie;
    CHECK(movie.State() == MovieState::Idle);
    CHECK(movie.Tick(1.0 / 60.0, false) == MovieAdvanceResult::Idle);

    // Unmounted stream transitions Unavailable -> Completed cleanly.
    CHECK(movie.Begin(MovieRequest::Unmounted("opening.str")) == MovieState::Unavailable);
    CHECK_FALSE(movie.IsPlaying());
    CHECK_FALSE(movie.IsFinished());
    CHECK(movie.Tick(1.0 / 60.0, false) == MovieAdvanceResult::Finished);
    CHECK(movie.State() == MovieState::Completed);
    CHECK(movie.IsFinished());
    CHECK(movie.Progress() == doctest::Approx(1.0f));

    // Mounted stream completes after advancing past total_frames.
    REQUIRE(movie.Begin({.movie_id = "intro.str",
                         .total_frames = 30u,
                         .frame_rate_hz = 15.0,
                         .allow_skip = true,
                         .stream_mounted = true}) == MovieState::Playing);
    CHECK(movie.Tick(1.0, false) == MovieAdvanceResult::Playing);
    CHECK(movie.CurrentFrame() == 15u);
    CHECK(movie.Progress() == doctest::Approx(0.5f));
    CHECK(movie.Tick(1.0, false) == MovieAdvanceResult::Finished);
    CHECK(movie.State() == MovieState::Completed);

    // Skippable stream exits immediately on skip_pressed.
    REQUIRE(movie.Begin({.movie_id = "cutscene.str",
                         .total_frames = 60u,
                         .frame_rate_hz = 15.0,
                         .allow_skip = true,
                         .stream_mounted = true}) == MovieState::Playing);
    CHECK(movie.Tick(0.1, true) == MovieAdvanceResult::Finished);
    CHECK(movie.State() == MovieState::Skipped);

    // Non-skippable stream ignores skip.
    REQUIRE(movie.Begin({.movie_id = "credits.str",
                         .total_frames = 60u,
                         .frame_rate_hz = 15.0,
                         .allow_skip = false,
                         .stream_mounted = true}) == MovieState::Playing);
    CHECK(movie.Tick(0.5, true) == MovieAdvanceResult::Playing);
    CHECK(movie.State() == MovieState::Playing);

    movie.Stop();
    CHECK(movie.State() == MovieState::Idle);
}

TEST_CASE("AreaTransitionController and FieldController support unbounded area IDs (>256)") {
    CHECK(AreaTransitionController::FormatNumericAreaId(24u) == "area024");
    CHECK(AreaTransitionController::FormatNumericAreaId(300u) == "area300");
    CHECK(AreaTransitionController::FormatNumericAreaId(1024u) == "area1024");
    CHECK(AreaTransitionController::ParseAnyAreaNumber("area300") == 300u);
    CHECK(AreaTransitionController::ParseAnyAreaNumber("1024") == 1024u);
    CHECK_FALSE(AreaTransitionController::ParseAnyAreaNumber("custom_citadel").has_value());

    GameContent content{};
    constexpr u32 kAreaCount = 320u;
    for (u32 i = 0u; i < kAreaCount; ++i) {
        content.areas.push_back(MakeFlatArea(AreaTransitionController::FormatNumericAreaId(i), 16u, 16u));
    }
    FieldMap named = MakeFlatArea("custom_citadel", 20u, 20u);
    Placement warp{};
    warp.kind = PlacementKind::Warp;
    warp.position = Vec2{5.0f, 5.0f};
    warp.destination = Vec2{7.0f, 9.0f};
    warp.value = 315u;
    named.placements.push_back(warp);
    content.areas.push_back(named);

    sim::SimWorld world{};
    RuntimeSessionState session{};
    RuntimeFeatureFlags features{};
    features.enable_triggers = false;
    FieldStory story{};
    FieldCamera camera{};
    FadeState fade{};
    u32 area_index = 0u;
    u32 scene_id = 0u;
    u32 scene_step = 0u;

    AreaTransitionController loader;
    loader.BeginLoad(content, {.area_id = "custom_citadel",
                               .spawn_pos = {5.0f, 5.0f},
                               .scene_id = 2u,
                               .scene_step = 1u,
                               .loading_ticks = 2u,
                               .fade_in_frames = 4u});
    AreaLoadContext lctx{world, content, session, features, story, camera, fade, area_index, scene_id, scene_step};
    CHECK(loader.Phase() == LoadingPhase::Preparing);
    CHECK(loader.Tick(lctx) == AreaLoadResult::Loading);
    CHECK(loader.Tick(lctx) == AreaLoadResult::Loading);
    CHECK(loader.Tick(lctx) == AreaLoadResult::Complete);
    CHECK(loader.Phase() == LoadingPhase::Ready);
    CHECK(area_index == kAreaCount);
    CHECK(loader.LoadingProgress() == doctest::Approx(1.0f));

    const FieldMap* active_area = AreaTransitionController::ResolveArea(content, area_index);
    REQUIRE(active_area != nullptr);
    CHECK(AreaTransitionController::FindPortal(*active_area, story, "area315") != nullptr);
    CHECK(AreaTransitionController::FindPortalAt(*active_area, story, Vec2{5.2f, 5.1f}, 1.0f) != nullptr);

    // Interacting with the portal warp produces StartWarp targeting area315 (>256).
    FieldController field;
    FieldTickContext fctx{world, content, active_area, features, session, story, camera, scene_id, scene_step};
    sim::InputSnapshot interact{};
    interact.pressed_mask = sim::HostInputConfirm;
    const FieldAction warp_action = field.Tick(fctx, interact, 1.0 / 60.0);
    CHECK(warp_action.kind == FieldActionKind::StartWarp);
    CHECK(warp_action.area.area_id == "area315");
    CHECK(warp_action.area.spawn_pos.x == doctest::Approx(7.0f));
    CHECK(warp_action.area.spawn_pos.y == doctest::Approx(9.0f));
    CHECK(AreaTransitionController::TryFindAreaIndex(content, warp_action.area.area_id) == 315u);

    // Walking >= 1 tile triggers opt-in field step regen inside FieldController::Tick.
    (void)SpawnPartyMember(world.Registry(), session.roster, 100, 400, 10, 100);
    field.SetStepRegenConfig({.mode = FieldRegenMode::Medium, .custom_percent = 0});
    sim::InputSnapshot walk_right{};
    walk_right.held_mask = sim::HostInputRight;
    for (u32 i = 0u; i < 20u; ++i) {
        (void)field.Tick(fctx, walk_right, 1.0 / 60.0);
    }
    CHECK(world.Registry().get<systems::Vitals>(session.roster.active_members[0]).hp > 100);
}
