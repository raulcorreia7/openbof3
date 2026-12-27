// Consolidated field domain rule tests: area collision, triggers, requests, placement,
// actor motion/turn/effects, block motion, movement step, route wait, rock collision, and dialogue.

#include <bof3/assets/schema/field_story.hpp>
#include <bof3/assets/schema/types.hpp>
#include <bof3/systems/core/scenario_state.hpp>
#include <bof3/systems/core/trigger_axis.hpp>
#include <bof3/systems/field/actor_effects_policy.hpp>
#include <bof3/systems/field/actor_motion.hpp>
#include <bof3/systems/field/actor_turn.hpp>
#include <bof3/systems/field/block_motion.hpp>
#include <bof3/systems/field/controls.hpp>
#include <bof3/systems/field/dialogue.hpp>
#include <bof3/systems/field/dialogue_menu.hpp>
#include <bof3/systems/field/movement_step.hpp>
#include <bof3/systems/field/placement.hpp>
#include <bof3/systems/field/requests.hpp>
#include <bof3/systems/field/rock_collision.hpp>
#include <bof3/systems/field/route_wait.hpp>

#include <algorithm>
#include <array>
#include <doctest/doctest.h>
#include <limits>
#include <map>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace {

using namespace bof3;

constexpr i32 Bits(u32 value) noexcept {
    return static_cast<i32>(value);
}

constexpr i32 Fix(i32 integer, u32 fraction = 0u) noexcept {
    return static_cast<i32>((static_cast<u32>(static_cast<u16>(integer)) << 16) | fraction);
}

// --- Area collision & ladder ---

TEST_CASE("FieldPath separation and footprint clearance are uncapped and per-world") {
    FieldControls a{};
    FieldControls b{};
    REQUIRE(a.Valid());
    CHECK_FALSE(a.path.separated({10.0, 20.0}, {10.99, 20.0}, 0, 0));
    CHECK(a.path.separated({10.0, 20.0}, {11.0, 20.0}, 0, 0));
    CHECK_FALSE(a.path.separated({500000.0, -300000.0}, {500100.5, -300000.0}, 100, 100));
    CHECK(a.path.separated({500000.0, -300000.0}, {500101.0, -300000.0}, 100, 100));

    const auto narrow = [](i32, i32) { return 1u; };
    const auto wide = [](i32, i32) { return 405u; };
    CHECK(a.path.footprint({2.25, 3.25}, {0}, narrow));
    CHECK_FALSE(a.path.footprint({2.75, 3.25}, {0}, narrow));
    CHECK(a.path.footprint({1000.75, -500.75}, {100}, wide));
    CHECK_FALSE(a.path.footprint({0, 0}, {64}, narrow));
    CHECK_FALSE(a.path.footprint({1e20, 0}, {1}, wide));
    CHECK_FALSE(a.path.footprint({0, std::numeric_limits<f64>::quiet_NaN()}, {1}, wide));

    a.path.separated = [](FieldPath::Point, FieldPath::Point, u32, u32) noexcept { return false; };
    CHECK_FALSE(a.path.separated({0.0, 0.0}, {100.0, 100.0}, 0, 0));
    CHECK(b.path.separated({0.0, 0.0}, {100.0, 100.0}, 0, 0));
    a.path.footprint = nullptr;
    CHECK_FALSE(a.Valid());
}

TEST_CASE("WalkCells blocked policy and PartyLadder climb machine are per-world") {
    FieldControls custom{};
    const FieldControls vanilla{};
    CHECK(vanilla.cells.blocked(WalkCells::Kind::Blocked));
    CHECK(vanilla.cells.blocked(WalkCells::Kind::Ladder));
    CHECK(vanilla.cells.blocked(WalkCells::Kind::Exit));
    CHECK_FALSE(vanilla.cells.blocked(WalkCells::Kind::Floor));
    CHECK_FALSE(vanilla.cells.blocked(WalkCells::Kind::Ledge));
    custom.cells.blocked = [](WalkCells::Kind) noexcept { return false; };
    CHECK_FALSE(custom.cells.blocked(WalkCells::Kind::Blocked));

    custom.ladder.rules.follow_gap = 500;
    CHECK(vanilla.ladder.follower_action(vanilla.ladder.rules, {true, 100, 350}) == PartyLadder::ClimbInput::Down);
    CHECK(custom.ladder.follower_action(custom.ladder.rules, {true, 100, 350}) == PartyLadder::ClimbInput::None);
    CHECK(vanilla.ladder.follower_action(vanilla.ladder.rules, {false, 100, 101}) == PartyLadder::ClimbInput::JumpOff);
    CHECK(vanilla.ladder.follower_action(vanilla.ladder.rules, {false, 100, 100}) == PartyLadder::ClimbInput::Up);

    struct MockClimb {
        PartyLadder::Facing facing = WalkStep::Facing::East;
        u32 timer{}, counter{};
        i32 z{500}, floor{100}, ahead{700}, grip{40}, rise{25}, jumped_gravity{}, scrolls{};
        PartyLadder::ClimbStep step = PartyLadder::ClimbStep::Grab;
        u32 phase{};
        std::vector<u32> anims;
    };
    static MockClimb* mock = nullptr;
    MockClimb state{};
    mock = &state;
    const PartyLadder::ClimbEffects fx{
        [] { return mock->facing; },
        [] { mock->facing = static_cast<PartyLadder::Facing>(static_cast<u32>(mock->facing) ^ 4u); },
        [] { return 0u; },
        [] { return true; },
        [] { return true; },
        [] { return true; },
        [] { return mock->timer; },
        [](u32 t) { return mock->timer = t; },
        [] { return mock->counter; },
        [](u32 c) { return mock->counter = c; },
        [] { return mock->z; },
        [](i32 z) { return mock->z = z; },
        [](i32 dz) { return mock->z += dz; },
        [] { return mock->floor; },
        [] { return mock->ahead; },
        [] { return mock->grip; },
        [] { return mock->rise; },
        [](PartyLadder::ClimbStep s) { mock->step = s; },
        [](u32 p) { mock->phase = p; },
        [](u32) { return 3u; },
        [] {},
        [](u32 id) { mock->anims.push_back(id); },
        [](u32 id) { mock->anims.push_back(id); },
        [] {},
        [] { return true; },
        [] {},
        [] {},
        [](i32) { ++mock->scrolls; },
        [] { ++mock->scrolls; },
        [] {},
        [] {},
        [](i32 g) { mock->jumped_gravity = g; },
        [] { return PartyLadder::ClimbInput::Up; },
        [] { return PartyLadder::FollowerGuide{true, 700, mock->z}; },
    };
    custom.ladder.rules.step = 200;
    custom.ladder.rules.jump_gravity = -20;
    custom.ladder.climb(custom.ladder, PartyLadder::ClimbMode::Leader, state.step, state.phase, fx);
    CHECK(state.step == PartyLadder::ClimbStep::Ladder);
    CHECK(state.anims == std::vector<u32>{0x3Du});
    custom.ladder.climb(custom.ladder, PartyLadder::ClimbMode::Leader, state.step, state.phase, fx);
    CHECK(state.z == 700);
    CHECK(state.step == PartyLadder::ClimbStep::Dismount);
    CHECK(state.scrolls == 2);
    custom.ladder.jump_off(custom.ladder.rules, fx);
    CHECK(state.facing == WalkStep::Facing::West);
    CHECK(state.jumped_gravity == -20);
}

// --- Field triggers ---

TEST_CASE("FieldStory selectors, saturating script vars, SameProgress, and FieldGuard") {
    FieldStory story;
    story.chapter = 3;
    story.scene = 7;
    story.leader = 5;
    CHECK(story.Test(0x0003, 0, 0));
    CHECK_FALSE(story.Test(0x0004, 0, 0));
    story.chapter.reset();
    CHECK(story.Test(0x0002, 2, 0));
    CHECK_FALSE(story.Test(0x0002, 3, 0));

    story = {};
    story.chapter = 3;
    story.conditions = {FieldStory::LocalFlag(3, 5), FieldStory::LocalFlag(4, 1)};
    CHECK(story.Test(0x0205, 0, 0));
    CHECK(story.Test(FieldStory::LocalFlag(4, 1), 0, 0));
    CHECK_FALSE(story.Test(FieldStory::LocalFlag(4, 2), 0, 0));

    story = {};
    story.script_vars = {5, -2, 256, 0};
    CHECK(story.Test(0x0305, 0, 0));
    CHECK(story.Test(0x0600, 0, 0));
    story.script_vars[1] = 211;
    CHECK(story.Test(0x04d3, 0, 0));
    story.scene = 7;
    CHECK(story.Test(0x0707, 0, 0));
    CHECK(story.Test(0x0802, 0, 2));
    CHECK(story.Test(0x0900, 0, 0));
    story.leader = 5;
    CHECK(story.Test(0x0b05, 0, 0));
    story.chapter = 3;
    CHECK(story.Test(0x0e04, 0, 0));
    CHECK_FALSE(story.Test(0x0e02, 0, 0));

    FieldStory first;
    first.chapter = 2;
    first.SetScriptVar(2, 4);
    FieldStory second = first;
    second.room = 7;
    CHECK(first.SameProgress(second));
    CHECK_FALSE(first == second);
    second.script_vars[2] = 5;
    CHECK_FALSE(first.SameProgress(second));

    first.SetScriptVar(3, std::numeric_limits<i32>::max());
    first.IncScriptVar(3, 50);
    CHECK(first.script_vars[3] == std::numeric_limits<i32>::max());
    first.SetScriptVar(3, std::numeric_limits<i32>::min());
    first.IncScriptVar(3, -1);
    CHECK(first.script_vars[3] == std::numeric_limits<i32>::min());

    story = {};
    story.chapter = 2;
    story.conditions = {FieldStory::LocalFlag(2, 4)};
    FieldGuard guard;
    guard.clauses.push_back({{0x0002, 0x0003}});
    guard.clauses.push_back({{FieldStory::LocalFlag(2, 4)}, true});
    CHECK_FALSE(guard.Matches(story, 0, 0));
    story.conditions.clear();
    CHECK(guard.Matches(story, 0, 0));
}

// --- Field requests ---

TEST_CASE("FieldRequests gates preserve masks, short-circuit leader switch, and allow overrides") {
    FieldRequests rules{};
    REQUIRE(rules.Valid());
    CHECK(FieldRequests::kMenuLock == 0x40u);
    CHECK(FieldRequests::kCameraLock == 0x2000u);
    CHECK(FieldRequests::kWalkBusyAll == 0x7u);
    CHECK(FieldRequests::kWalkAcceptLock == 0x10u);
    CHECK(FieldRequests::kSceneLoadBlocks == 0x69u);

    CHECK(rules.can_accept({0, 0, 1, 0, 0}));
    CHECK_FALSE(rules.can_accept({1, 0, 1, 0, 0}));
    CHECK_FALSE(rules.can_accept({0, 4, 1, 0, 0}));
    CHECK(rules.can_accept({0, 0, 2, 0, 0}));
    CHECK(rules.can_accept({0, 0, 2, 1, 0}));
    CHECK_FALSE(rules.can_accept({0, 0, 3, 1, 0}));
    CHECK(rules.can_accept({0, 0, 3, 1, 1}));
    CHECK_FALSE(rules.can_accept({0, 0, 3, 6, 2}));

    struct Probe {
        i32 calls{};
        bool result{true};
    };
    const auto probe_fn = [](void* ctx) noexcept {
        auto* p = static_cast<Probe*>(ctx);
        ++p->calls;
        return p->result;
    };
    Probe p{};
    CHECK_FALSE(rules.leader_switch({1, 0, 0, true, &p, probe_fn}));
    CHECK(p.calls == 0);
    CHECK_FALSE(rules.leader_switch({2, 0x10, 0, true, &p, probe_fn}));
    CHECK(p.calls == 0);
    CHECK(rules.leader_switch({2, 0, 0, true, &p, probe_fn}));
    CHECK(p.calls == 1);
    CHECK_FALSE(rules.leader_switch({2, 0, 0, true, nullptr, nullptr}));

    CHECK(rules.menu_request({true, 0}));
    CHECK_FALSE(rules.menu_request({true, 0x40}));
    CHECK(rules.camera_look({true, 0}));
    CHECK_FALSE(rules.camera_look({true, 0x2000}));
    CHECK(rules.scene_camera({true, 0, 0}));
    CHECK_FALSE(rules.scene_camera({true, 0, 0x69}));
    CHECK_FALSE(rules.scene_camera({true, 0x2000, 0}));

    rules.can_accept = nullptr;
    CHECK_FALSE(rules.Valid());
}

// --- Placement ---

struct PlacementScript {
    std::vector<i32> cell_test_results;
    std::vector<std::array<i32, 5>> cell_test_calls;
    std::vector<PlacementRules::HeightStep> step_results;
    std::vector<std::array<i32, 3>> step_calls;
    std::vector<i32> map_results;
    std::vector<std::pair<i32, i32>> map_calls;
    std::vector<i32> find_modes;
    std::vector<i32> height_sets;
    i32 field_flag{}, field_reads{}, height_result{}, find_result{-1}, actor_z{100}, blocked_calls{};
    bool blocked_result{};
    std::string events;
    usize cell_idx{}, step_idx{}, map_idx{};

    static i32 OnCellCode(void* c, i32 x, i32 y) {
        auto* s = static_cast<PlacementScript*>(c);
        s->map_calls.emplace_back(x, y);
        return s->map_idx < s->map_results.size() ? s->map_results[s->map_idx++] : 0;
    }
    static i32 OnCellTest(void* c, i32 x, i32 y, i32 flag, i32 wanted, u8 mask) {
        auto* s = static_cast<PlacementScript*>(c);
        s->cell_test_calls.push_back({wanted, static_cast<i32>(mask), x, y, flag});
        return s->cell_idx < s->cell_test_results.size() ? s->cell_test_results[s->cell_idx++] : 1;
    }
    static i32 OnHeightRead(void* c, i32, i32) {
        auto* s = static_cast<PlacementScript*>(c);
        s->events.push_back('h');
        return s->height_result;
    }
    static PlacementRules::HeightStep OnHeightStep(void* c, i32 x, i32 y, u32 dir) {
        auto* s = static_cast<PlacementScript*>(c);
        s->step_calls.push_back({x, y, static_cast<i32>(dir)});
        s->events.push_back('s');
        return s->step_idx < s->step_results.size() ? s->step_results[s->step_idx++] : PlacementRules::HeightStep{};
    }
    static i32 OnFindActor(void* c, i32, i32, i32 mode) {
        auto* s = static_cast<PlacementScript*>(c);
        s->find_modes.push_back(mode);
        s->events.push_back('n');
        return s->find_result;
    }
    static i32 OnActorHeight(void* c) {
        auto* s = static_cast<PlacementScript*>(c);
        s->events.push_back('a');
        return s->actor_z;
    }
    static void OnSetHeight(void* c, i32 h) {
        auto* s = static_cast<PlacementScript*>(c);
        s->height_sets.push_back(h);
        s->actor_z = static_cast<i16>(h);
        s->events.push_back('z');
    }
    static i32 OnFieldFlags(void* c) {
        auto* s = static_cast<PlacementScript*>(c);
        ++s->field_reads;
        return s->field_flag;
    }

    PlacementRules::MapCellsQuery MapQ(i32 x, i32 y, i32 flag, i32 wanted, u8 mask) {
        return {x, y, flag, wanted, mask, this, &OnCellCode};
    }
    PlacementRules::PlacementQuery PlaceQ(i32 x, i32 y, i32 flag = 0, i32 range = 0) {
        return {x,
                y,
                flag,
                range,
                this,
                &OnCellTest,
                &OnHeightRead,
                &OnHeightStep,
                &OnFindActor,
                &OnActorHeight,
                &OnSetHeight,
                &OnFieldFlags};
    }
};

TEST_CASE("PlacementRules map cells and blocked probe order cover narrow, wide, and mask branches") {
    PlacementRules rules;
    REQUIRE(rules.Valid());
    PlacementScript s;

    // Narrow fractional corner reads + mask bit.
    s = {};
    s.map_results = {0x12, 0x12, 0x10, 0x12};
    CHECK(rules.test_map_cells(s.MapQ(0x00028000, 0x00038000, 0, 0x12, 0), rules) == 0);
    CHECK(s.map_calls == std::vector<std::pair<i32, i32>>{{2, 3}, {3, 3}, {2, 4}, {3, 4}});

    s = {};
    s.map_results = {0x1E, 0, 0x1F, 0};
    CHECK(rules.test_map_cells(s.MapQ(0x00020000, 0x00030001, 0, 0x10, 1), rules) == 1);

    // Wide aligned position probes 9 cells including 16-bit wrap.
    s = {};
    s.map_results.assign(9, 0x12);
    CHECK(rules.test_map_cells(s.MapQ(0x7FFF0000, Bits(0x80000000u), 1, 0x12, 0), rules) == 1);
    REQUIRE(s.map_calls.size() == 9u);
    CHECK(s.map_calls[0] == std::pair<i32, i32>{32767, -32768});
    CHECK(s.map_calls[8] == std::pair<i32, i32>{32766, -32769});

    // Empty queries fail closed.
    CHECK(rules.test_map_cells({}, rules) == 0);
    CHECK(rules.test_placement({}, rules) == 1);
    CHECK(rules.cells_blocked({}, rules));

    // cells_blocked short-circuits on 0 and respects field flag branch for 0x11.
    s = {};
    CHECK_FALSE(rules.cells_blocked(s.PlaceQ(0x00028001, 0x00038001, 7), rules));
    CHECK(s.cell_test_calls.size() == 12u);
    CHECK(s.field_reads == 1);
    s = {};
    s.field_flag = 1;
    CHECK_FALSE(rules.cells_blocked(s.PlaceQ(0x00028001, 0x00038001, 7), rules));
    CHECK(s.cell_test_calls.size() == 11u);
    s = {};
    s.cell_test_results = {0x100};
    CHECK(rules.cells_blocked(s.PlaceQ(0x00028001, 0x00038001, 7), rules));
    CHECK(s.cell_test_calls.size() == 1u);
}

TEST_CASE("PlacementRules narrow and wide placement check steps, height range, and actor height swap") {
    PlacementRules rules;
    rules.cells_blocked = [](const PlacementRules::PlacementQuery& q, const PlacementRules&) noexcept {
        auto* s = static_cast<PlacementScript*>(q.context);
        ++s->blocked_calls;
        s->events.push_back('b');
        return s->blocked_result;
    };
    PlacementScript s;

    // Narrow fractional probes 3 directions and restores actor height around FindActor.
    s = {};
    s.actor_z = 123;
    CHECK(rules.test_placement(s.PlaceQ(0x00020001, 0x00038001, 0x100, -5), rules) == 0);
    CHECK(s.events == "bssshaznz");
    CHECK(s.height_sets == std::vector<i32>{-5, 123});
    CHECK(s.actor_z == 123);
    CHECK(s.find_modes == std::vector<i32>{0});

    // Step height > 64 and active blocks immediately.
    s = {};
    s.step_results = {{65, true}};
    CHECK(rules.test_placement(s.PlaceQ(0x00020001, 0x00030000), rules) == 1);
    CHECK(s.events == "bs");

    // Range boundaries: [-292, 192] relative to floor.
    s = {};
    s.height_result = -100;
    CHECK(rules.test_placement(s.PlaceQ(0x00020000, 0x00030000, 0, -293), rules) == 1);
    CHECK(rules.test_placement(s.PlaceQ(0x00020000, 0x00030000, 0, -292), rules) == 0);
    s = {};
    CHECK(rules.test_placement(s.PlaceQ(0x00020000, 0x00030000, 0, 193), rules) == 1);
    CHECK(rules.test_placement(s.PlaceQ(0x00020000, 0x00030000, 0, 192), rules) == 0);

    // Wide aligned position executes all 14 boundary probes and wraps 16-bit Coord boundaries.
    s = {};
    CHECK(rules.test_placement(s.PlaceQ(0x7FFF0000, Bits(0x80000000u), 0x101), rules) == 0);
    REQUIRE(s.step_calls.size() == 14u);
    CHECK(s.step_calls[0] == std::array<i32, 3>{0x7FFF8000, Bits(0x80008000u), 4});
    CHECK(s.step_calls[7] == std::array<i32, 3>{Bits(0x80000000u), Bits(0x80008000u), 1});
    CHECK(s.step_calls[13] == std::array<i32, 3>{0x7FFE8000, 0x7FFF8000, 0});
    CHECK(s.find_modes == std::vector<i32>{1});

    s = {};
    s.step_results.assign(14, {});
    s.step_results[5] = {65, true};
    CHECK(rules.test_placement(s.PlaceQ(0x00020000, 0x00030000, 0x101), rules) == 1);
    CHECK(s.step_calls.size() == 6u);
}

// --- Actor motion & turn ---

TEST_CASE("ActorMotion integrates positive velocities with half-cell mask and resets fields") {
    const ActorMotion motion{};
    REQUIRE(motion.Valid());
    CHECK(motion.apply_velocity({1, -1}, 0, 0) == ActorMotion::Point{0, -32768});
    CHECK(motion.apply_velocity({0x00007FFF, 0x00017FFF}, 2, 2) == ActorMotion::Point{0x00008000, 0x00018000});
    CHECK(motion.apply_velocity({0, 0}, -1, -0x00010000) == ActorMotion::Point{0, 0});
    CHECK(motion.apply_velocity({0x7FFFFFFF, 0x7FFFFFFF}, 1, 1) ==
          ActorMotion::Point{Bits(0x80000000u), Bits(0x80000000u)});

    ActorMotion::ResetState state{};
    state.self = {7, 9, 0x45, 0xAB, 0xCD, 1, 2, 3, 4, 5};
    state.current = {0x41, 0x77, 0x55, 0x33, 0x02, 0xEE, 0xBEEF, 0xCAFE};
    const auto reset = motion.reset(state);
    CHECK(reset.self.scale_x == 0x10000);
    CHECK(reset.self.scale_y == 0x10000);
    CHECK(reset.self.active_flags == 0);
    CHECK(reset.current.callback_index == 0xFF);
    CHECK(reset.current.script_cursor == 0);
}

TEST_CASE("ActorTurn ramps, activation, signed wrap, and random facing match retail rules") {
    TurnRamps ramps;
    ramps.slots.resize(513);
    ActorTurn rules;
    REQUIRE(rules.Valid());
    ramps.slots.back().flags = 3;
    ramps.Start(512, 1, 2, {-15, 20, 42});
    const auto first = ramps.Advance(512, rules);
    CHECK(first.x == -15);
    CHECK(first.z == 42);
    CHECK(ramps.Moving(512));
    const auto second = ramps.Advance(512, rules);
    CHECK(second.x == 0);
    CHECK(second.z == 42);
    CHECK_FALSE(ramps.Moving(512));

    CHECK(rules.ramp_active(0x0A));
    CHECK_FALSE(rules.ramp_active(0x0B));
    ActorTurn::Ramp ramp{0xFF, -128, 127, 0xA5, {1, 2, 3}};
    const auto cleared = rules.clear(ramp);
    CHECK(cleared.flags == 0);
    CHECK(cleared.frames_xy == 0);
    CHECK(cleared.delta.x == 1);

    const auto stepped = rules.step({3, -128, 0, 9, {4, -5, 6}});
    CHECK(stepped.step_xy);
    CHECK_FALSE(stepped.step_z);
    CHECK(stepped.ramp.frames_xy == 127);
    CHECK(stepped.ramp.frames_z == 0);

    CHECK_FALSE(rules.random(9u, 0u).changed);
    CHECK(rules.random(9u, 0u).direction == 9u);
    CHECK(rules.random(8u, 0u).changed);
    CHECK(rules.random(8u, 0u).direction == 1u);
}

// --- Block motion ---

TEST_CASE("BlockMotion solidity, path probe, claim/release footprint, and push/slide/shatter") {
    BlockMotion blocks{};
    REQUIRE(blocks.Valid());
    CHECK_FALSE(blocks.solid(0u));
    CHECK_FALSE(blocks.solid(0x20u));
    CHECK_FALSE(blocks.solid(0x80u));
    CHECK_FALSE(blocks.solid(0xA0u));
    CHECK_FALSE(blocks.solid(0xC0u));
    CHECK(blocks.solid(0xFFu));

    struct Trace {
        u32 solid_mask{};
        i32 solid_calls{}, height_calls{}, signal_calls{};
        std::array<i32, 4> heights{10, 10, 10, 10};
        std::vector<std::pair<i32, i32>> claimed;
        u32 writes{};
    };
    static Trace* active = nullptr;
    Trace tr{};
    active = &tr;

    BlockMotion::PathProbe p{
        Fix(4, 0x1234u),
        Fix(7, 0xABCDu),
        [](i32, i32, i32) { return 3; },
        [](u32) { ++active->signal_calls; },
        [](i32, i32) {
            const auto bit = static_cast<u32>(active->solid_calls++);
            return static_cast<i32>((active->solid_mask >> bit) & 1u);
        },
        [](i32, i32) { return active->heights[static_cast<u32>(active->height_calls++)]; },
    };
    CHECK_FALSE(blocks.blocked(p));
    CHECK(tr.signal_calls == 1);
    CHECK(tr.solid_calls == 4);
    CHECK(tr.height_calls == 4);

    tr = {};
    active = &tr;
    tr.solid_mask = 1u << 2;
    CHECK(blocks.blocked(p));
    CHECK(tr.solid_calls == 3);
    CHECK(tr.height_calls == 2);

    tr = {};
    active = &tr;
    tr.heights = {12, 11, 12, 12};
    CHECK(blocks.blocked(p));
    CHECK(tr.height_calls == 4);

    tr = {};
    active = &tr;
    BlockMotion::CellEffects fx{
        [](i32, i32, u32) {},
        [](i32, i32) { return 0x40u + active->writes; },
        [](i32 cx, i32 cy, u32) {
            active->claimed.emplace_back(cx, cy);
            ++active->writes;
        },
    };
    const u32 saved = blocks.claim(Fix(5, 0x100u), Fix(9, 0x200u), fx);
    CHECK(saved == (0x40u | (0x41u << 8) | (0x42u << 16) | (0x43u << 24)));
    CHECK(tr.claimed == std::vector<std::pair<i32, i32>>{{5, 9}, {6, 9}, {5, 10}, {6, 10}});
    active = nullptr;

    const auto push = blocks.push(5u, -1, 0, Fix(10, 0x4000u), Fix(20, 0x8000u));
    CHECK(push.vx == -2);
    CHECK(push.timer == 16u);
    CHECK(blocks.push_response(false) == BlockMotion::Response::Slide);
    CHECK(blocks.push_response(true) == BlockMotion::Response::Shatter);
    CHECK(blocks.slide(Fix(10), Fix(20), 2, -3, 0u, true).timer == 255u);
    const auto angel = blocks.slide(BlockMotion::kAngelX - 1, BlockMotion::kAngelY, 1, 0, 1u, true);
    CHECK(angel.finished);
    CHECK(angel.flag == BlockMotion::FlagAction::Set);
    CHECK(blocks.shatter(1u).clear);
    CHECK(blocks.shatter(0u).timer == 255u);
    CHECK(blocks.start(0xFFu, 7u).mode == 0u);
}

// --- Actor effects ---

TEST_CASE("ActorEffects toss arcs, launch, fall, anim-once, and linked offsets") {
    const ActorEffects policy{};
    REQUIRE(policy.Valid());
    CHECK(policy.rules.arcs[0].rise == 0x300000);
    CHECK(policy.rules.arcs[2].rise == 0x100000);
    CHECK(policy.rules.fall_clearance == 0x80);
    CHECK(policy.toss_stage(0u) == ActorEffects::TossStage::Start);
    CHECK(policy.toss_stage(3u) == ActorEffects::TossStage::ClearSelf);
    CHECK(policy.toss_stage(4u) == ActorEffects::TossStage::None);
    CHECK(policy.anim_once_stage(1u) == ActorEffects::AnimOnceStage::Play);
    CHECK(policy.anim_once_stage(3u) == ActorEffects::AnimOnceStage::None);

    struct LaunchCtx {
        mutable i32 loads{}, vz{}, mode{}, x{}, y{}, z{};
        void LoadArc(i32 v, i32, u8 m) const {
            ++loads;
            vz = v;
            mode = m;
        }
        void SetPosition(i32 px, i32 py, i32 pz) const {
            x = px;
            y = py;
            z = pz;
        }
        void SetVerticalSpeed(i32 v) const { vz = v; }
        void AnimLoop() const {}
        void SetDrawMode() const {}
    } lctx;
    ActorEffects::TossLaunchState st{};
    st.x = 0x10000;
    st.y = 0x20000;
    st.z = 0x30000;
    st.vx = 0x100;
    st.vy = -0x200;
    st.floor = 3;
    st.step = 1;
    ActorEffects::ApplyTossLaunch(policy.rules, st, lctx);
    CHECK(lctx.loads == 1);
    CHECK(lctx.mode == 1);
    CHECK(lctx.z == 0x230000);
    CHECK(lctx.vz == 0x180000);

    ActorEffects::LinkedOffsetState link{};
    link.index = 4;
    link.slot_count = 34;
    link.screen_x = 0xFFF0;
    link.screen_y = -0x20;
    link.draw_layer = 7;
    link.target_screen_x = 0x0020;
    link.target_screen_y = 0x0010;
    link.target_flags = 0x01;
    const auto visible = policy.linked_offset(link);
    CHECK(visible.write);
    CHECK(visible.screen_x == 0x0010);
    CHECK(visible.screen_y == -0x10);
    CHECK_FALSE(visible.clear_self);

    link.target_flags = 0xFE;
    CHECK(policy.linked_offset(link).clear_self);
    link.hidden = true;
    CHECK_FALSE(policy.linked_offset(link).write);
    link.index = 34;
    CHECK_FALSE(policy.linked_offset(link).clear_self);
}

TEST_CASE("ActorEffects toss fall sound/wrap and one-shot anim mirror/countdown") {
    const ActorEffects policy{};
    struct FallCtx {
        mutable std::vector<i32> order;
        mutable u32 mode{};
        void SetMode(u8 m) const {
            order.push_back(1);
            mode = m;
        }
        void PlaySound() const { order.push_back(2); }
        ActorEffects::Motion GetMotion() const {
            order.push_back(3);
            return {0x10000, 0x300000, 0x80000};
        }
        void SetPositionZ(i32) const { order.push_back(4); }
        void SetVerticalSpeed(i32) const { order.push_back(5); }
        void AnimLoop() const { order.push_back(6); }
        void SetDrawMode() const { order.push_back(7); }
    } fctx;
    ActorEffects::ApplyTossFall(policy.rules, {0x80, 0, 1, false}, fctx);
    CHECK(fctx.order == std::vector<i32>{1, 2, 3, 4, 5, 6, 7});
    CHECK(fctx.mode == 2);
    fctx.order.clear();
    ActorEffects::ApplyTossFall(policy.rules, {-1, 0, 0xFF, false}, fctx);
    CHECK(fctx.mode == 0);

    struct AnimCtx {
        mutable u32 mirror{}, script{}, timer{};
        mutable i32 modes{};
        u32 step_result{1}, timer_val{1};
        u8 opt{9}, cur{9};
        void SelectScene(u32) const {}
        void SetScaleFlag(u32) const {}
        void SetActiveFlags(u32) const {}
        static u32 ActionByte() { return 0x85u; }
        void SetMirror(u32 m) const { mirror = m; }
        void SelectScript(u32 sc) const { script = sc; }
        void SetMode(u32) const { ++modes; }
        u32 StepOnce() const { return step_result; }
        u32 Timer() const { return timer_val; }
        void SetTimer(u32 t) const { timer = t; }
        ActorEffects::AnimOncePlayStatus Status() const { return {opt, cur}; }
        void AddGridActor() const {}
    } actx;
    ActorEffects::ApplyAnimOnceStart({0x1234u}, actx);
    CHECK(actx.mirror == 1u);
    CHECK(actx.script == 5u);
    actx.modes = 0;
    ActorEffects::ApplyAnimOncePlay(actx);
    CHECK(actx.timer == 0u);
    CHECK(actx.modes == 2);
}

// --- Movement step & route wait ---

TEST_CASE("MovementStep init, velocity, camera wrap, advance, surface, and refresh") {
    const MovementStep rules{};
    REQUIRE(rules.Valid());
    CHECK(rules.init(0, 120, -120, 0x1234) == MovementStep::InitSetup{});
    CHECK(rules.init(1, 3, -4, 0x1234) == MovementStep::InitSetup{true, 0, 4, 3, 16, 0x123400});
    CHECK(rules.camera_owner(2u));
    CHECK_FALSE(rules.camera_owner(3u));
    CHECK(rules.init_velocity(3, 4, 1, 0) == MovementStep::Velocity{0, 0});
    CHECK(rules.init_velocity(-3, 4, 4, 4) == MovementStep::Velocity{-6144, 8192});
    CHECK(rules.init_camera(255, 1, -1, 0x7FFF8000, -0x7FFF8000) ==
          MovementStep::Camera{2040, 0, INT32_MIN, INT32_MIN});

    CHECK(rules.advance({0x7FFFFFFF, -1, 32767, 1, -1, 256, 0, 0}) ==
          MovementStep::Advance{INT32_MIN, -2, -32768, 255, 256});
    CHECK(rules.advance({0, 0, 0, 0, 0, INT32_MAX, 1, 1}) == MovementStep::Advance{0, 0, -1, 0, INT32_MIN});

    CHECK(rules.surface({-1, 100, 50, 10, 5, 2, 3}) == MovementStep::Surface{100, true, true, false, false, 0});
    CHECK(rules.surface({-1, 100, 50, 10, 5, 1, 6}) == MovementStep::Surface{100, true, false, true, false, 1});
    CHECK(rules.surface({-1, 50, 50, 10, 5, 0, 3}) == MovementStep::Surface{50, false, false, true, true, 0});

    CHECK(rules.refresh(1, 1) == MovementStep::Refresh::None);
    CHECK(rules.refresh(0, 1) == MovementStep::Refresh::Restart);
    CHECK(rules.refresh(0, 0) == MovementStep::Refresh::Finish);
    CHECK(rules.restart(0, 2) == MovementStep::Restart{8, 255});
}

TEST_CASE("RouteWait countdown, facing rotation, and slope priority over lock") {
    const RouteWait rules{};
    REQUIRE(rules.Valid());
    CHECK(rules.advance(0u).resume);
    CHECK(rules.advance(1u).remaining == 0u);
    CHECK_FALSE(rules.advance(1u).resume);
    CHECK(rules.respond({false, true, true, false}) == RouteWait::Step::Blocked);
    CHECK(rules.respond({true, true, false, false}) == RouteWait::Step::Move);
    CHECK(rules.respond({true, true, true, true}) == RouteWait::Step::Restore);

    constexpr std::array<u8, 4> kOrder{5, 1, 7, 3};
    CHECK(rules.alternative(RouteWait::Facing::North, kOrder, 0) == RouteWait::Facing::South);
    CHECK(rules.alternative(RouteWait::Facing::North, kOrder, kOrder.size()) == RouteWait::Facing::None);
    CHECK(rules.rotate(RouteWait::Facing::West) == RouteWait::Facing::North);

    const auto slope = rules.synchronize({true, true, true, true, true, true});
    CHECK(slope.action == RouteWait::Motion::Slope);
    CHECK_FALSE(slope.reset);
    const auto locked = rules.synchronize({false, true, true, true, true, true});
    CHECK(locked.action == RouteWait::Motion::Stop);
    const auto update = rules.synchronize({false, false, false, false, true, false});
    CHECK(update.action == RouteWait::Motion::Update);
    CHECK(update.moving);
    CHECK(update.reset);
}

// --- Rock collision ---

struct RockTrace {
    i32 grid_r[4]{1, 1, 1, 1}, height_r[4]{}, code_r[4]{}, probe_r[4]{1, 1, 1, 1};
    i32 grid_n{}, height_n{}, code_n{}, probe_n{}, actor_r{-1}, party_r{-1}, slot{};
    i32 last_x{}, last_y{}, last_cx{}, last_cy{};
    std::string events;

    static i32 Grid(void* c, i32 x, i32 y) {
        auto* t = static_cast<RockTrace*>(c);
        t->last_cx = x;
        t->last_cy = y;
        t->events.push_back('g');
        return t->grid_r[t->grid_n++ & 3];
    }
    static i32 Height(void* c, i32 x, i32 y) {
        auto* t = static_cast<RockTrace*>(c);
        t->last_x = x;
        t->last_y = y;
        t->events.push_back('h');
        return t->height_r[t->height_n++ & 3];
    }
    static i32 Code(void* c, i32 x, i32 y) {
        auto* t = static_cast<RockTrace*>(c);
        t->last_cx = x;
        t->last_cy = y;
        t->events.push_back('c');
        return t->code_r[t->code_n++ & 3];
    }
    static i32 Probe(void* c, i32, i32, u32) {
        auto* t = static_cast<RockTrace*>(c);
        t->events.push_back('p');
        return t->probe_r[t->probe_n++ & 3];
    }
    static i32 FindActor(void* c, i32, i32, i32) {
        auto* t = static_cast<RockTrace*>(c);
        t->events.push_back('f');
        return t->actor_r;
    }
    static void SignalActor(void* c, i32 s) {
        auto* t = static_cast<RockTrace*>(c);
        t->slot = s;
        t->events.push_back('a');
    }
    static i32 FindParty(void* c, i32, i32, i32) {
        auto* t = static_cast<RockTrace*>(c);
        t->events.push_back('p');
        return t->party_r;
    }
    static void SignalParty(void* c, i32 s) {
        auto* t = static_cast<RockTrace*>(c);
        t->slot = s;
        t->events.push_back('s');
    }
    static void End(void* c) { static_cast<RockTrace*>(c)->events.push_back('e'); }
    static void Loop(void* c) { static_cast<RockTrace*>(c)->events.push_back('l'); }
    static void Draw(void* c) { static_cast<RockTrace*>(c)->events.push_back('d'); }
};

TEST_CASE("RockCollision cell, point walk, edge transform, hit, and projectile rules") {
    RockCollision rules{};
    REQUIRE(rules.Valid());
    RockTrace t{};

    // Cell test: empty grid short-circuits; cliff accepts drop <= 256 only.
    t.grid_r[0] = 0;
    CHECK(rules.cell_blocked(nullptr,
                             {0x10001, 0x1FFFF, 10, &t, &RockTrace::Grid, &RockTrace::Height, &RockTrace::Code}));
    CHECK(t.events == "g");
    t = {};
    t.code_r[0] = 0xF0;
    CHECK(rules.cell_blocked(nullptr,
                             {0x10000, 0x10000, 256, &t, &RockTrace::Grid, &RockTrace::Height, &RockTrace::Code}));
    t = {};
    t.code_r[0] = 0xF0;
    CHECK_FALSE(rules.cell_blocked(
        nullptr, {0x10000, 0x10000, 257, &t, &RockTrace::Grid, &RockTrace::Height, &RockTrace::Code}));

    // Point walk: uneven ground above rock blocks before next cell.
    t = {};
    t.height_r[0] = 10;
    t.height_r[1] = 11;
    RockCollision::PointQuery pq{};
    pq.x = 0x00028000;
    pq.y = 0x00030001;
    pq.velocity_x = 5;
    pq.actor_z = 10;
    pq.context = &t;
    pq.height_probe = &RockTrace::Probe;
    pq.grid = &RockTrace::Grid;
    pq.height_sample = &RockTrace::Height;
    pq.cell_code = &RockTrace::Code;
    CHECK(rules.point_blocked(nullptr, pq, rules));
    CHECK(t.events == "ghcph");

    // Rock hit prefers actor, then party, and skips signal on slot 0.
    t = {};
    t.actor_r = -1;
    t.party_r = 0;
    RockCollision::HitQuery hq{0,
                               0,
                               &t,
                               &RockTrace::FindActor,
                               &RockTrace::SignalActor,
                               &RockTrace::FindParty,
                               &RockTrace::SignalParty,
                               &RockTrace::End,
                               &RockTrace::Loop,
                               &RockTrace::Draw};
    CHECK(rules.rock_hit(nullptr, hq));
    CHECK(t.events == "fpeld");

    // Projectile hit: height > leader_z + 64 blocks before cell code; low byte 0x11 hits.
    t = {};
    t.height_r[0] = 75;
    RockCollision::ProjectileQuery prq{
        0, 0, 10, &t, &RockTrace::FindActor, &RockTrace::SignalActor, &RockTrace::Height, &RockTrace::Code};
    CHECK(rules.projectile_hit(nullptr, prq));
    CHECK(t.events == "fh");
    t = {};
    t.height_r[0] = 74;
    t.code_r[0] = 0x111;
    CHECK(rules.projectile_hit(nullptr, prq));
    CHECK(t.events == "fhc");

    // Edge transform shifts only when active cardinal half-cell bit matches.
    RockCollision custom{};
    static i32 ex = 0;
    static i32 ey = 0;
    custom.point_blocked = [](void*, const RockCollision::PointQuery& q, const RockCollision&) noexcept {
        ex = q.x;
        ey = q.y;
        return true;
    };
    RockCollision::PointQuery edge{};
    edge.x = 0x00028000;
    edge.y = 0x00030000;
    edge.direction = RockCollision::kFacingRight;
    CHECK(custom.blocked_at_edge(nullptr, edge, custom));
    CHECK(ex == 0x00038000);
    CHECK(ey == 0x00030000);
}

// --- Dialogue & DialogueMenu (inline fixture) ---

struct DialogueFixture {
    struct TextEntry {
        std::string locale, key, text;
    };
    std::map<std::string, bool, std::less<>> flags;
    std::map<std::string, i64, std::less<>> variables;
    i64 chapter{};
    std::vector<TextEntry> texts;
    std::vector<DialogueWrite> writes;
    u64 commit_calls{};
    bool reject_commit{};

    void AddText(std::string key, std::string text, std::string locale = "en") {
        texts.push_back({std::move(locale), std::move(key), std::move(text)});
    }
    static bool ReadFlag(void* u, std::string_view k, bool& out) noexcept {
        const auto& f = *static_cast<const DialogueFixture*>(u);
        const auto it = f.flags.find(k);
        if (it == f.flags.end()) return false;
        out = it->second;
        return true;
    }
    static bool ReadVar(void* u, std::string_view k, i64& out) noexcept {
        const auto& f = *static_cast<const DialogueFixture*>(u);
        const auto it = f.variables.find(k);
        if (it == f.variables.end()) return false;
        out = it->second;
        return true;
    }
    static bool ReadChapter(void* u, i64& out) noexcept {
        out = static_cast<const DialogueFixture*>(u)->chapter;
        return true;
    }
    static bool Commit(void* u, std::span<const DialogueWrite> batch) noexcept {
        auto& f = *static_cast<DialogueFixture*>(u);
        ++f.commit_calls;
        if (f.reject_commit) return false;
        f.writes.assign(batch.begin(), batch.end());
        for (const auto& w : batch) {
            if (w.kind == DialogueValueKind::Flag)
                f.flags[std::string(w.key)] = w.flag;
            else if (w.kind == DialogueValueKind::Variable)
                f.variables[std::string(w.key)] = w.value;
            else if (w.kind == DialogueValueKind::Chapter)
                f.chapter = w.value;
            else
                return false;
        }
        return true;
    }
    static std::string_view Resolve(void* u, std::string_view k, std::string_view loc) noexcept {
        for (const auto& e : static_cast<const DialogueFixture*>(u)->texts) {
            if (e.locale == loc && e.key == k) return e.text;
        }
        return {};
    }
    DialogueContext Context(std::string_view locale = "en") noexcept {
        return {this, ReadFlag, ReadVar, ReadChapter, Commit, Resolve, locale, 32};
    }
};

DialogueNode DLine(std::string id, std::string text_key, std::string target, std::string speaker = {}) {
    return {std::move(id), DialogueLine{std::move(speaker), std::move(text_key), std::move(target)}};
}
DialogueNode DEnd(std::string id, std::string ending_key) {
    return {std::move(id), DialogueEnd{std::move(ending_key)}};
}
DialogueChoice DChoice(std::string id, std::string text_key, std::string target,
                       std::vector<DialogueCondition> conds = {}, std::vector<DialogueEffect> fx = {}) {
    return {std::move(id), std::move(text_key), std::move(conds), std::move(fx), std::move(target)};
}
DialogueNode DChoose(std::string id, std::string prompt_key, std::vector<DialogueChoice> choices) {
    return {std::move(id), DialogueChoiceNode{std::move(prompt_key), std::move(choices)}};
}
DialogueNode DBranch(std::string id, std::vector<DialogueBranchEdge> edges) {
    return {std::move(id), DialogueBranch{std::move(edges)}};
}

TEST_CASE("Dialogue validates malformed stories and stages atomic choice/branch commits") {
    DialogueStory bad;
    bad.initial = "missing";
    bad.nodes.push_back(DLine("line", "", "nowhere"));
    bad.nodes.push_back(DChoose("dup", "", {}));
    bad.nodes.push_back(DBranch("dup", {}));
    bad.nodes.push_back(DEnd("end", ""));
    const auto diags = Validate(bad);
    const auto has = [&](DialogueIssue issue) {
        return std::ranges::any_of(diags, [issue](const auto& d) { return d.issue == issue; });
    };
    CHECK(has(DialogueIssue::EmptyStoryID));
    CHECK(has(DialogueIssue::DuplicateNodeID));
    CHECK(has(DialogueIssue::MissingInitial));
    CHECK(has(DialogueIssue::MissingTarget));
    CHECK(has(DialogueIssue::EmptyChoiceList));
    CHECK(has(DialogueIssue::EmptyBranch));
    CHECK(has(DialogueIssue::EmptyEndingKey));

    DialogueFixture fx;
    DialogueRunner bad_runner(bad, fx.Context());
    CHECK_FALSE(bad_runner.Valid());
    CHECK_FALSE(bad_runner.Start());
    CHECK(bad_runner.Blocked() == DialogueBlock::MalformedStory);

    DialogueStory story;
    story.id = "chain";
    story.initial = "hub";
    story.nodes.push_back(DChoose(
        "hub", "hub.prompt",
        {DChoice("take", "c.take", "check",
                 {DialogueFlagCondition{"allowed", true},
                  DialogueVariableCondition{"score", DialogueCompare::GreaterEqual, 10}},
                 {DialogueVariableEffect{"score", DialogueVariableOp::Add, 5},
                  DialogueFlagEffect{"brave", DialogueFlagOp::Toggle}, DialogueChapterEffect{3}}),
         DChoice("overflow", "c.ov", "done", {},
                 {DialogueVariableEffect{"score", DialogueVariableOp::Add, std::numeric_limits<i64>::max()}})}));
    story.nodes.push_back(DBranch("check", {{
                                               {DialogueVariableCondition{"score", DialogueCompare::Equal, 15}},
                                               {DialogueVariableEffect{"score", DialogueVariableOp::Subtract, 4}},
                                               "done",
                                           }}));
    story.nodes.push_back(DEnd("done", "ending.done"));

    fx.flags = {{"allowed", true}, {"brave", false}};
    fx.variables = {{"score", 10}};
    fx.AddText("ending.done", "Done.");
    DialogueRunner runner(story, fx.Context());
    REQUIRE(runner.Start());
    CHECK_FALSE(runner.Choose("overflow"));
    CHECK(runner.Blocked() == DialogueBlock::InvalidEffect);
    CHECK(fx.commit_calls == 0);

    REQUIRE(runner.Start());
    REQUIRE(runner.Choose("take"));
    CHECK(runner.Status() == DialogueStatus::Ended);
    CHECK(runner.Frame().text == "Done.");
    CHECK(fx.commit_calls == 1);
    CHECK(fx.variables["score"] == 11);
    CHECK(fx.flags["brave"]);
    CHECK(fx.chapter == 3);
}

TEST_CASE("Dialogue guards branch loops, round-trips cursors, localizes, and scales past 255 choices") {
    DialogueStory loop;
    loop.id = "loop";
    loop.initial = "spin";
    loop.nodes.push_back(DBranch("spin", {{{}, {DialogueVariableEffect{"c", DialogueVariableOp::Add, 1}}, "spin"}}));
    DialogueFixture fx;
    fx.variables["c"] = 5;
    auto ctx = fx.Context();
    ctx.max_branch_steps = 4;
    DialogueRunner loop_runner(loop, ctx);
    CHECK_FALSE(loop_runner.Start());
    CHECK(loop_runner.Blocked() == DialogueBlock::BranchStepLimit);
    CHECK(fx.commit_calls == 0);

    DialogueStory wide;
    wide.id = "wide";
    wide.initial = "root";
    std::vector<DialogueChoice> choices;
    for (usize i = 0; i < 300; ++i) {
        const std::string s = std::to_string(i);
        wide.nodes.push_back(DEnd("end." + s, "ending." + s));
        choices.push_back(DChoice("c." + s, "t." + s, "end." + s));
    }
    wide.nodes.push_back(DChoose("root", "prompt", std::move(choices)));
    fx.AddText("prompt", "Prompt EN", "en");
    fx.AddText("prompt", "プロンプト", "ja");

    DialogueRunner en_runner(wide, fx.Context("en"));
    REQUIRE(en_runner.Start());
    CHECK(en_runner.Frame().text == "Prompt EN");
    CHECK(en_runner.Frame().choices.size() == 300u);
    const DialogueCursor saved = en_runner.Cursor();

    DialogueRunner ja_runner(wide, fx.Context("ja"));
    REQUIRE(ja_runner.Resume(saved));
    CHECK(ja_runner.Frame().text == "プロンプト");
    CHECK(ja_runner.Frame().choices.back().text == "t.299");
    CHECK_FALSE(ja_runner.Frame().choices.back().resolved);
    REQUIRE(ja_runner.Choose("c.299"));
    CHECK(ja_runner.Status() == DialogueStatus::Ended);
    CHECK(ja_runner.Frame().node_id == "end.299");
    CHECK_FALSE(ja_runner.Resume({.story = "other", .node = "root", .status = DialogueStatus::Active}));
}

TEST_CASE("DialogueMenu pages text, gates choices, handles cancel, and handles empty/max sizes") {
    DialogueStory story;
    story.id = "menu";
    story.initial = "open";
    story.nodes.push_back(DLine("open", "open.text", "pick"));
    story.nodes.push_back(
        DChoose("pick", "pick.prompt",
                {DChoice("locked", "l.text", "done", {DialogueFlagCondition{"open", true}}),
                 DChoice("alpha", "a.text", "done", {}, {DialogueFlagEffect{"picked", DialogueFlagOp::Set}}),
                 DChoice("beta", "b.text", "done")}));
    story.nodes.push_back(DEnd("done", "done.text"));

    DialogueFixture fx;
    fx.flags = {{"open", false}, {"picked", false}};
    fx.AddText("open.text", "one\ntwo\nthree\n\ffour");
    fx.AddText("pick.prompt", "p1\np2\np3");
    fx.AddText("done.text", "end");
    DialogueRunner runner(story, fx.Context());
    REQUIRE(runner.Start());

    DialogueMenu menu;
    menu.lines_per_page = 2;
    menu.choices_per_page = 2;
    REQUIRE(menu.Resume(runner.Frame()));
    CHECK(menu.Page(runner.Frame()).pages == 3u);
    CHECK(menu.Advance(runner.Frame(), {.confirm = true, .cancel = true}).action == DialogueMenu::Action::Cancel);
    CHECK(menu.Page(runner.Frame()).page == 0u);
    CHECK(menu.Advance(runner.Frame(), {.confirm = true}).action == DialogueMenu::Action::Page);
    CHECK(menu.Advance(runner.Frame(), {.confirm = true}).action == DialogueMenu::Action::Page);
    CHECK(menu.Advance(runner.Frame(), {.confirm = true}).action == DialogueMenu::Action::Advance);
    REQUIRE(runner.Advance());

    CHECK(menu.Advance(runner.Frame(), {}).mode == DialogueMenu::Mode::Choices);
    CHECK_FALSE(menu.Choices(runner.Frame()).open);
    CHECK(menu.Advance(runner.Frame(), {.confirm = true}).action == DialogueMenu::Action::Page);
    CHECK(menu.Choices(runner.Frame()).open);
    CHECK(menu.SelectedChoice(runner.Frame()) == "alpha");
    CHECK(menu.Advance(runner.Frame(), {.down = true}).moved);
    CHECK(menu.SelectedChoice(runner.Frame()) == "beta");
    CHECK(menu.Advance(runner.Frame(), {.up = true}).moved);
    const auto chosen = menu.Advance(runner.Frame(), {.confirm = true});
    CHECK(chosen.action == DialogueMenu::Action::Choose);
    CHECK(chosen.choice_id == "alpha");
    REQUIRE(runner.Choose(chosen.choice_id));
    CHECK(fx.flags["picked"]);
    CHECK(menu.Advance(runner.Frame(), {.confirm = true}).action == DialogueMenu::Action::Close);

    DialogueMenu wide_menu;
    wide_menu.choices_per_page = std::numeric_limits<usize>::max();
    DialogueRunner r2(story, fx.Context());
    REQUIRE(r2.Start());
    REQUIRE(r2.Advance());
    REQUIRE(wide_menu.Resume(r2.Frame()));
    CHECK(wide_menu.Choices(r2.Frame()).pages == 1u);
}

} // namespace
