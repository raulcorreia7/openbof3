#include <engine/core/strings.hpp>
#include <engine/sim/physics.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <doctest/doctest.h>
#include <entt/entity/registry.hpp>

namespace {

using namespace engine::sim;

PhysicsWorld make_test_world(u32& out_char_id) {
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
    world.set_heightfield(std::move(hf));

    // Climbable step box at x=[3, 4], height 0.35 (<= 0.45 step_height)
    (void)world.add_static_box(Aabb{Vec3{3.0f, 0.0f, 3.0f}, Vec3{4.0f, 0.95f, 6.0f}});
    // Tall wall at x=[7, 8] spanning z=[0, 20] to test wall slide
    (void)world.add_static_box(Aabb{Vec3{7.0f, 0.0f, 0.0f}, Vec3{8.0f, 5.0f, 20.0f}});

    CharacterBody init{};
    init.position = Vec3{1.0f, 2.0f, 4.5f};
    out_char_id = world.create_character(init);
    return world;
}

TEST_CASE("physics_test: world context owns optional physics and independent replay state") {
    entt::registry active;
    entt::registry other;
    auto& physics = active.ctx().emplace<PhysicsWorld>();
    const auto id = physics.create_character({});
    physics.step(1.0f / 60.0f);
    CHECK(other.ctx().find<PhysicsWorld>() == nullptr);

    auto& replay = other.ctx().emplace<PhysicsWorld>();
    replay.restore(physics.snapshot());
    const auto next = physics.create_character({});
    CHECK(replay.create_character({}) == next);
    CHECK(replay.state_hash() == physics.state_hash());

    REQUIRE(active.ctx().erase<PhysicsWorld>());
    CHECK(active.ctx().find<PhysicsWorld>() == nullptr);
    CHECK(replay.character(id) != nullptr);
    CHECK(replay.tick_index() == 1u);
    auto& fresh = active.ctx().emplace<PhysicsWorld>();
    CHECK(fresh.tick_index() == 0u);
    CHECK(fresh.character(id) == nullptr);
}

TEST_CASE("physics_test: test_deterministic_replay_and_snapshot") {
    u32 id1 = 0;
    u32 id2 = 0;
    PhysicsWorld w1 = make_test_world(id1);
    PhysicsWorld w2 = make_test_world(id2);

    constexpr f32 kDt = 1.0f / 60.0f;
    PhysicsSnapshot mid_snap{};

    for (u32 tick = 0; tick < 180; ++tick) {
        CharacterInput in{};
        in.wish_velocity = Vec3{4.0f, 0.0f, 1.5f};
        in.jump = (tick == 40u);
        const std::array<std::pair<u32, CharacterInput>, 1> frame_in{{{id1, in}}};
        w1.step(kDt, frame_in);

        const std::array<std::pair<u32, CharacterInput>, 1> frame_in2{{{id2, in}}};
        w2.step(kDt, frame_in2);

        if (tick == 90u) {
            mid_snap = w1.snapshot();
        }
    }

    // 1. Two independent runs produce bit-identical state hashes!
    REQUIRE_MESSAGE(w1.state_hash() == w2.state_hash(), "deterministic physics replay diverged!");

    const CharacterBody* ch1 = w1.character(id1);
    REQUIRE_MESSAGE(ch1 != nullptr, "character missing");
    // Wall at x=7.0 stops X progress while Z wall-slides cleanly!
    REQUIRE_MESSAGE((ch1->position.x < 7.05f && ch1->position.z > 5.0f), "wall-slide behavior mismatch");

    // 2. Snapshot/restore mid-run and replay ticks 91..179 must match continuous run bit-for-bit!
    w2.restore(mid_snap);
    for (u32 tick = 91; tick < 180; ++tick) {
        CharacterInput in{};
        in.wish_velocity = Vec3{4.0f, 0.0f, 1.5f};
        in.jump = (tick == 40u);
        const std::array<std::pair<u32, CharacterInput>, 1> frame_in2{{{id2, in}}};
        w2.step(kDt, frame_in2);
    }
    REQUIRE_MESSAGE(w1.state_hash() == w2.state_hash(), "snapshot/restore mid-run replay diverged!");
}

TEST_CASE("physics_test: engine_physics_box3d_rigid_bodies_raycast_and_overlap") {
    engine::physics::PhysicsWorld world;
    CHECK(engine::core::StrView(engine::physics::PhysicsWorld::backend_name()) == "box3d");

    // Static floor slab at y in [-1, 0]
    const u32 floor_id = world.add_static_box(engine::physics::Aabb{{-10.0f, -1.0f, -10.0f}, {10.0f, 0.0f, 10.0f}});
    CHECK(floor_id > 0u);

    // Dynamic sphere dropped from y = 5.0 onto the floor
    engine::physics::RigidBodyDesc ball_desc{};
    ball_desc.kind = engine::physics::BodyKind::Dynamic;
    ball_desc.shape = engine::physics::ShapeKind::Sphere;
    ball_desc.position = {0.0f, 5.0f, 0.0f};
    ball_desc.radius = 0.5f;
    const u32 ball_id = world.create_rigid_body(ball_desc);
    REQUIRE(ball_id > 0u);

    // Raycast straight down from y = 10 should hit the sphere at y ~ 5.5
    const auto hit = world.raycast({0.0f, 10.0f, 0.0f}, {0.0f, -1.0f, 0.0f}, 20.0f);
    REQUIRE(hit.hit);
    CHECK(hit.body_id == ball_id);
    CHECK(hit.point.y > 5.0f);

    // Overlap AABB around the sphere should return ball_id
    const auto overlaps = world.overlap_aabb(engine::physics::Aabb{{-1.0f, 4.0f, -1.0f}, {1.0f, 6.0f, 1.0f}});
    CHECK(std::ranges::find(overlaps, ball_id) != overlaps.end());

    // Step simulation: sphere falls under gravity and lands on the static floor (resting around y ~= 0.5)
    for (int i = 0; i < 120; ++i) {
        world.step(1.0f / 60.0f);
    }
    const auto final_pos = world.body_position(ball_id);
    REQUIRE(final_pos.has_value());
    CHECK(final_pos->y < 1.5f);
    CHECK(final_pos->y > 0.2f);
}

} // namespace
