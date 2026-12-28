#include <engine/core/strings.hpp>
#include <engine/sim/physics.hpp>
#include <engine/sim/runtime.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <doctest/doctest.h>

namespace {

using namespace sim;

PhysicsWorld MakeTestWorld(u32& out_char_id) {
    PhysicsWorld world;

    // 16x16 heightfield with gentle ramp on X
    Heightfield hf{};
    hf.width = 16;
    hf.depth = 16;
    hf.cell_size = 1.0f;
    hf.origin = Vec3{0.0f, 0.0f, 0.0f};
    hf.heights.resize(16u * 16u, 0.0f);
    for (u32 z = 0; z < 16; ++z) {
        for (u32 x = 0; x < 16; ++x) {
            hf.heights[z * 16u + x] = static_cast<f32>(x) * 0.2f; // gentle walkable slope
        }
    }
    world.SetHeightfield(std::move(hf));

    // Climbable step box at x=[3, 4], height 0.35 (<= 0.45 step_height)
    (void)world.AddStaticBox(Aabb{Vec3{3.0f, 0.0f, 3.0f}, Vec3{4.0f, 0.95f, 6.0f}});
    // Tall wall at x=[7, 8] spanning z=[0, 20] to test wall slide
    (void)world.AddStaticBox(Aabb{Vec3{7.0f, 0.0f, 0.0f}, Vec3{8.0f, 5.0f, 20.0f}});

    CharacterBody init{};
    init.position = Vec3{1.0f, 2.0f, 4.5f};
    out_char_id = world.CreateCharacter(init);
    return world;
}

TEST_CASE("physics_test: runtime owns optional physics and independent replay state") {
    sim::SimRuntime active;
    sim::SimRuntime other;
    CHECK(active.Physics() == nullptr);
    CHECK(other.Physics() == nullptr);

    auto& physics = active.EnablePhysics();
    CHECK(active.Physics() == &physics);
    const auto id = physics.CreateCharacter({});
    physics.Step(1.0f / 60.0f);
    CHECK(other.Physics() == nullptr);

    auto& replay = other.EnablePhysics();
    replay.Restore(physics.Snapshot());
    const auto next = physics.CreateCharacter({});
    CHECK(replay.CreateCharacter({}) == next);
    CHECK(replay.StateHash() == physics.StateHash());
    CHECK(replay.Character(id) != nullptr);
    CHECK(replay.TickIndex() == 1u);
}

TEST_CASE("physics_test: test_deterministic_replay_and_snapshot") {
    u32 id1 = 0;
    u32 id2 = 0;
    PhysicsWorld w1 = MakeTestWorld(id1);
    PhysicsWorld w2 = MakeTestWorld(id2);

    constexpr f32 kDt = 1.0f / 60.0f;
    PhysicsSnapshot mid_snap{};

    for (u32 tick = 0; tick < 180; ++tick) {
        CharacterInput in{};
        in.wish_velocity = Vec3{4.0f, 0.0f, 1.5f};
        in.jump = (tick == 40u);
        const std::array<std::pair<u32, CharacterInput>, 1> frame_in{{{id1, in}}};
        w1.Step(kDt, frame_in);

        const std::array<std::pair<u32, CharacterInput>, 1> frame_in2{{{id2, in}}};
        w2.Step(kDt, frame_in2);

        if (tick == 90u) {
            mid_snap = w1.Snapshot();
        }
    }

    // 1. Two independent runs produce bit-identical state hashes!
    REQUIRE_MESSAGE(w1.StateHash() == w2.StateHash(), "deterministic physics replay diverged!");

    const CharacterBody* ch1 = w1.Character(id1);
    REQUIRE_MESSAGE(ch1 != nullptr, "character missing");
    // Wall at x=7.0 stops X progress while Z wall-slides cleanly!
    REQUIRE_MESSAGE((ch1->position.x < 7.05f && ch1->position.z > 5.0f), "wall-slide behavior mismatch");

    // 2. Snapshot/restore mid-run and replay ticks 91..179 must match continuous run bit-for-bit!
    w2.Restore(mid_snap);
    for (u32 tick = 91; tick < 180; ++tick) {
        CharacterInput in{};
        in.wish_velocity = Vec3{4.0f, 0.0f, 1.5f};
        in.jump = (tick == 40u);
        const std::array<std::pair<u32, CharacterInput>, 1> frame_in2{{{id2, in}}};
        w2.Step(kDt, frame_in2);
    }
    REQUIRE_MESSAGE(w1.StateHash() == w2.StateHash(), "snapshot/restore mid-run replay diverged!");
}

TEST_CASE("physics_test: engine_physics_box3d_rigid_bodies_raycast_and_overlap") {
    sim::PhysicsWorld world;
    CHECK(core::StrView(sim::PhysicsWorld::BackendName()) == "box3d");

    // Static floor slab at y in [-1, 0]
    const u32 floor_id = world.AddStaticBox(sim::Aabb{{-10.0f, -1.0f, -10.0f}, {10.0f, 0.0f, 10.0f}});
    CHECK(floor_id > 0u);

    // Dynamic sphere dropped from y = 5.0 onto the floor
    sim::RigidBodyDesc ball_desc{};
    ball_desc.kind = sim::BodyKind::Dynamic;
    ball_desc.shape = sim::ShapeKind::Sphere;
    ball_desc.position = {0.0f, 5.0f, 0.0f};
    ball_desc.radius = 0.5f;
    const u32 ball_id = world.CreateRigidBody(ball_desc);
    REQUIRE(ball_id > 0u);

    // Raycast straight down from y = 10 should hit the sphere at y ~ 5.5
    const auto hit = world.Raycast({0.0f, 10.0f, 0.0f}, {0.0f, -1.0f, 0.0f}, 20.0f);
    REQUIRE(hit.hit);
    CHECK(hit.body_id == ball_id);
    CHECK(hit.point.y > 5.0f);

    // Overlap AABB around the sphere should return ball_id
    const auto overlaps = world.OverlapAabb(sim::Aabb{{-1.0f, 4.0f, -1.0f}, {1.0f, 6.0f, 1.0f}});
    CHECK(std::ranges::find(overlaps, ball_id) != overlaps.end());

    // Step simulation: sphere falls under gravity and lands on the static floor (resting around y ~= 0.5)
    for (int i = 0; i < 120; ++i) {
        world.Step(1.0f / 60.0f);
    }
    const auto final_pos = world.BodyPosition(ball_id);
    REQUIRE(final_pos.has_value());
    CHECK(final_pos->y < 1.5f);
    CHECK(final_pos->y > 0.2f);
}

TEST_CASE("physics_test: large broadphase deterministic parity and sorted unique OverlapAabb") {
    constexpr usize kBoxCount = 1024u;
    constexpr usize kCharCount = 64u;
    constexpr f32 kDt = 1.0f / 60.0f;

    auto run_world = []() {
        PhysicsWorld world;
        // Oversized ground slab stays outside the spatial hash grid cell expansion cap.
        (void)world.AddStaticBox(Aabb{Vec3{-60.0f, -1.0f, -60.0f}, Vec3{60.0f, 0.0f, 60.0f}});
        constexpr usize kSide = 32u;
        for (usize i = 0u; i + 1u < kBoxCount; ++i) {
            const f32 gx = static_cast<f32>(i % kSide) * 2.5f - 40.0f;
            const usize row = i / kSide;
            const f32 gz = static_cast<f32>(row) * 2.5f - 40.0f;
            const f32 h = (i % 5u == 0u) ? 0.35f : 2.5f;
            (void)world.AddStaticBox(Aabb{Vec3{gx, 0.0f, gz}, Vec3{gx + 1.0f, h, gz + 1.0f}});
        }

        std::vector<std::pair<u32, CharacterInput>> inputs;
        inputs.reserve(kCharCount);
        for (usize c = 0u; c < kCharCount; ++c) {
            CharacterBody init{};
            init.position = Vec3{static_cast<f32>((c * 3u) % kSide) * 2.5f - 38.3f, 1.5f,
                                 static_cast<f32>((c * 7u) % kSide) * 2.5f - 38.3f};
            const u32 id = world.CreateCharacter(init);
            CharacterInput in{};
            in.wish_velocity = Vec3{(c % 2u) != 0u ? 3.5f : -3.5f, 0.0f, (c % 3u) != 0u ? 2.5f : -2.5f};
            inputs.emplace_back(id, in);
        }
        std::ranges::reverse(inputs);
        // Duplicate ID keeps the first matching input entry.
        inputs.emplace_back(inputs.front().first, CharacterInput{.wish_velocity = Vec3{99.0f, 0.0f, 99.0f}});

        for (u32 tick = 0u; tick < 20u; ++tick) {
            world.Step(kDt, inputs);
        }
        return world.StateHash();
    };

    CHECK(run_world() == run_world());

    PhysicsWorld overlap_world;
    constexpr usize kOverlaps = 128u;
    std::vector<u32> expected_ids;
    expected_ids.reserve(kOverlaps);
    for (usize i = 0u; i < kOverlaps; ++i) {
        const f32 off = static_cast<f32>(i) * 0.01f;
        expected_ids.push_back(
            overlap_world.AddStaticBox(Aabb{Vec3{-1.0f + off, 0.0f, -1.0f + off}, Vec3{1.0f + off, 2.0f, 1.0f + off}}));
    }
    const auto hits = overlap_world.OverlapAabb(Aabb{Vec3{-2.0f, -1.0f, -2.0f}, Vec3{3.0f, 3.0f, 3.0f}});
    CHECK(hits == expected_ids);
}

TEST_CASE("physics_test: rigid bodies participate in Snapshot, Restore, and StateHash") {
    constexpr f32 kDt = 1.0f / 60.0f;
    PhysicsWorld w1;
    PhysicsWorld w2;
    (void)w1.AddStaticBox(Aabb{Vec3{-10.0f, -1.0f, -10.0f}, Vec3{10.0f, 0.0f, 10.0f}});
    (void)w2.AddStaticBox(Aabb{Vec3{-10.0f, -1.0f, -10.0f}, Vec3{10.0f, 0.0f, 10.0f}});

    RigidBodyDesc ball{};
    ball.kind = BodyKind::Dynamic;
    ball.shape = ShapeKind::Sphere;
    ball.position = Vec3{0.0f, 6.0f, 0.0f};
    ball.radius = 0.5f;
    const u32 b1 = w1.CreateRigidBody(ball);
    const u32 b2 = w2.CreateRigidBody(ball);
    REQUIRE(b1 == b2);

    const u64 h_initial = w1.StateHash();
    for (int i = 0; i < 30; ++i) {
        w1.Step(kDt);
        w2.Step(kDt);
    }
    const u64 h_mid = w1.StateHash();
    CHECK(h_mid != h_initial);
    CHECK(w1.StateHash() == w2.StateHash());

    const PhysicsSnapshot mid_snap = w1.Snapshot();
    REQUIRE(mid_snap.rigid_bodies.size() == 1u);
    CHECK(mid_snap.rigid_bodies[0].id == b1);

    // Spawn an extra rigid body after snapshot and advance further; Restore must remove it and restore b1 state.
    RigidBodyDesc box{};
    box.kind = BodyKind::Dynamic;
    box.shape = ShapeKind::Box;
    box.position = Vec3{3.0f, 8.0f, 0.0f};
    const u32 extra_id = w2.CreateRigidBody(box);
    REQUIRE(w2.BodyPosition(extra_id).has_value());

    for (int i = 0; i < 30; ++i) {
        w1.Step(kDt);
        w2.Step(kDt);
    }
    CHECK(w1.StateHash() != w2.StateHash());

    w2.Restore(mid_snap);
    CHECK_FALSE(w2.BodyPosition(extra_id).has_value());
    CHECK(w2.StateHash() == h_mid);
    for (int i = 0; i < 30; ++i) {
        w2.Step(kDt);
    }
    CHECK(w2.StateHash() == w1.StateHash());
    REQUIRE(w1.BodyPosition(b1).has_value());
    REQUIRE(w2.BodyPosition(b2).has_value());
    CHECK(w2.BodyPosition(b2)->y == doctest::Approx(w1.BodyPosition(b1)->y));

    // Restoring into a brand-new world reconstructs rigid bodies with identical state hash.
    PhysicsWorld fresh;
    fresh.Restore(mid_snap);
    CHECK(fresh.StateHash() == h_mid);
    REQUIRE(fresh.BodyPosition(b1).has_value());
}

} // namespace
