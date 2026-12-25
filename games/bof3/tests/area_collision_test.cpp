#include <bof3/assets/schema/types.hpp>
#include <bof3/systems/field/field_controls.hpp>

#include <doctest/doctest.h>
#include <limits>
#include <vector>

namespace {

using namespace bof3;

TEST_CASE("FieldPath reach separation & footprint clearance are uncapped and per-world") {
    FieldControls world_a{};
    FieldControls world_b{};
    REQUIRE(world_a.Valid());
    REQUIRE(world_b.Valid());

    // Default separation: half-extents (reach + 1) * 0.5 -> limit = (r1 + r2 + 2) * 0.5.
    CHECK_FALSE(world_a.path.separated({10.0, 20.0}, {10.99, 20.0}, 0, 0));
    CHECK(world_a.path.separated({10.0, 20.0}, {11.0, 20.0}, 0, 0));
    CHECK_FALSE(world_a.path.separated({10.0, 20.0}, {10.0, 22.4}, 1, 2));
    CHECK(world_a.path.separated({10.0, 20.0}, {10.0, 22.5}, 1, 2));

    // Uncapped coordinates and large footprints (no 16-bit/8-bit wrap).
    CHECK_FALSE(world_a.path.separated({500000.0, -300000.0}, {500100.5, -300000.0}, 100, 100));
    CHECK(world_a.path.separated({500000.0, -300000.0}, {500101.0, -300000.0}, 100, 100));

    // Footprint clearance with half-cell quadrants and uncapped reach.
    const auto narrow = [](bof3::i32, bof3::i32) { return 1u; };
    const auto offset = [](bof3::i32, bof3::i32) { return 2u; };
    const auto wide = [](bof3::i32, bof3::i32) { return 405u; };
    CHECK(world_a.path.footprint({2.25, 3.25}, {0}, narrow));
    CHECK_FALSE(world_a.path.footprint({2.75, 3.25}, {0}, narrow));
    CHECK(world_a.path.footprint({2.75, 3.25}, {0}, offset));
    CHECK_FALSE(world_a.path.footprint({2.75, 3.75}, {0}, offset));
    CHECK(world_a.path.footprint({1000.75, -500.75}, {100}, wide));
    CHECK_FALSE(world_a.path.footprint({0, 0}, {64}, narrow));
    CHECK_FALSE(world_a.path.footprint({1e20, 0}, {1}, wide));
    CHECK_FALSE(world_a.path.footprint({0, std::numeric_limits<bof3::f64>::quiet_NaN()}, {1}, wide));

    // Per-world override does not affect world_b.
    world_a.path.separated = [](FieldPath::Point, FieldPath::Point, bof3::u32, bof3::u32) noexcept { return false; };
    CHECK_FALSE(world_a.path.separated({0.0, 0.0}, {100.0, 100.0}, 0, 0));
    CHECK(world_b.path.separated({0.0, 0.0}, {100.0, 100.0}, 0, 0));

    // Validity rejects null policies.
    world_a.path.footprint = nullptr;
    CHECK_FALSE(world_a.path.Valid());
    CHECK_FALSE(world_a.Valid());
    CHECK(world_b.Valid());
}

TEST_CASE("WalkCells blocked policy and PartyLadder climb rules are stateless, uncapped, and per-world") {
    FieldControls custom{};
    const FieldControls vanilla{};

    CHECK(vanilla.cells.blocked(WalkCells::Kind::Blocked));
    CHECK(vanilla.cells.blocked(WalkCells::Kind::Layer));
    CHECK(vanilla.cells.blocked(WalkCells::Kind::Ladder));
    CHECK(vanilla.cells.blocked(WalkCells::Kind::Exit));
    CHECK_FALSE(vanilla.cells.blocked(WalkCells::Kind::Floor));
    CHECK_FALSE(vanilla.cells.blocked(WalkCells::Kind::Ledge));
    CHECK_FALSE(vanilla.cells.blocked(WalkCells::Kind::Threshold));

    custom.cells.blocked = [](WalkCells::Kind) noexcept { return false; };
    CHECK_FALSE(custom.cells.blocked(WalkCells::Kind::Blocked));
    CHECK(vanilla.cells.blocked(WalkCells::Kind::Blocked));

    // Follower climb guidance respects per-world uncapped follow_gap.
    custom.ladder.rules.follow_gap = 500;
    const PartyLadder::FollowerGuide near_gap{true, 100, 350};
    CHECK(vanilla.ladder.follower_action(vanilla.ladder.rules, near_gap) == PartyLadder::ClimbInput::Down);
    CHECK(custom.ladder.follower_action(custom.ladder.rules, near_gap) == PartyLadder::ClimbInput::None);
    const PartyLadder::FollowerGuide non_climbing_below{false, 100, 101};
    CHECK(vanilla.ladder.follower_action(vanilla.ladder.rules, non_climbing_below) == PartyLadder::ClimbInput::JumpOff);
    const PartyLadder::FollowerGuide non_climbing_same{false, 100, 100};
    CHECK(vanilla.ladder.follower_action(vanilla.ladder.rules, non_climbing_same) == PartyLadder::ClimbInput::Up);

    // Full climb state machine runs cleanly on custom rules without touching vanilla.
    struct MockClimb {
        PartyLadder::Facing facing = WalkStep::Facing::East;
        bof3::u32 span = 0;
        bool leader = true;
        bool scroll_ok = true;
        bool frame_due = true;
        bof3::u32 timer = 0;
        bof3::u32 counter = 0;
        bof3::i32 z = 500;
        bof3::i32 floor = 100;
        bof3::i32 ahead = 700;
        bof3::i32 grip = 40;
        bof3::i32 rise = 25;
        PartyLadder::ClimbStep step = PartyLadder::ClimbStep::Grab;
        bof3::u32 phase = 0;
        bof3::i32 jumped_gravity = 0;
        bool exited = false;
        bool left_bottom = false;
        std::vector<bof3::u32> anims;
        bof3::i32 scrolls = 0;
    };
    static MockClimb* mock = nullptr;
    MockClimb state{};
    mock = &state;
    const PartyLadder::ClimbEffects fx{
        [] { return mock->facing; },
        [] { mock->facing = static_cast<PartyLadder::Facing>(static_cast<bof3::u32>(mock->facing) ^ 4u); },
        [] { return mock->span; },
        [] { return mock->leader; },
        [] { return mock->scroll_ok; },
        [] { return mock->frame_due; },
        [] { return mock->timer; },
        [](bof3::u32 t) { return mock->timer = t; },
        [] { return mock->counter; },
        [](bof3::u32 c) { return mock->counter = c; },
        [] { return mock->z; },
        [](bof3::i32 z) { return mock->z = z; },
        [](bof3::i32 dz) { return mock->z += dz; },
        [] { return mock->floor; },
        [] { return mock->ahead; },
        [] { return mock->grip; },
        [] { return mock->rise; },
        [](PartyLadder::ClimbStep s) { mock->step = s; },
        [](bof3::u32 p) { mock->phase = p; },
        [](bof3::u32) { return 3u; },
        [] {},
        [](bof3::u32 id) { mock->anims.push_back(id); },
        [](bof3::u32 id) { mock->anims.push_back(id); },
        [] {},
        [] { return true; },
        [] {},
        [] {},
        [](bof3::i32) { ++mock->scrolls; },
        [] { ++mock->scrolls; },
        [] { mock->exited = true; },
        [] { mock->left_bottom = true; },
        [](bof3::i32 g) { mock->jumped_gravity = g; },
        [] { return PartyLadder::ClimbInput::Up; },
        [] { return PartyLadder::FollowerGuide{true, 700, mock->z}; },
    };

    custom.ladder.rules.step = 200; // uncapped climb step
    custom.ladder.rules.jump_gravity = -20;
    custom.ladder.climb(custom.ladder, PartyLadder::ClimbMode::Leader, state.step, state.phase, fx);
    CHECK(state.step == PartyLadder::ClimbStep::Ladder);
    REQUIRE(state.anims.size() == 1u);
    CHECK(state.anims[0] == 0x3Du);

    // One climb_up with step=200 reaches z=700 >= 700-40 -> transitions to Dismount and scrolls.
    custom.ladder.climb(custom.ladder, PartyLadder::ClimbMode::Leader, state.step, state.phase, fx);
    CHECK(state.z == 700);
    CHECK(state.step == PartyLadder::ClimbStep::Dismount);
    CHECK(state.scrolls == 2);

    // Jump off applies custom jump_gravity and flips East -> West.
    custom.ladder.jump_off(custom.ladder.rules, fx);
    CHECK(state.facing == WalkStep::Facing::West);
    CHECK(state.jumped_gravity == -20);
    CHECK(vanilla.ladder.rules.jump_gravity == -8);

    custom.ladder.climb = nullptr;
    CHECK_FALSE(custom.ladder.Valid());
    CHECK_FALSE(custom.Valid());
    CHECK(vanilla.Valid());
}

} // namespace
