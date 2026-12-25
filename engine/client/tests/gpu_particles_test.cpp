#include <engine/client/gpu_particles.hpp>

#include <cmath>
#include <doctest/doctest.h>
#include <fixtures/allocation_counter.hpp>
#include <vector>

namespace {

using namespace client;
using namespace core;

TEST_CASE("gpu_particles: presets, bursts, socket attachment, and double buffering") {
    GpuParticleSystem sys;
    sys.Reserve(256u);
    const GpuEmitterPreset preset = MakeSparkEmitterPreset();
    sys.SetPreset(preset);
    sys.SetSocketTransform(Vec3{2.0f, 3.0f, -1.0f}, Vec3{0.0f, 1.0f, 0.0f});

    core::Xoshiro256PlusPlus rng{42u};
    const u32 buf_before = sys.ActiveBufferIndex();
    sys.Step(1.0f / 60.0f, rng);
    CHECK(sys.ActiveBufferIndex() == 1u - buf_before);
    CHECK(sys.LiveCount() >= 24u);
    CHECK(sys.DrawIndirectArgs().vertex_count == kGpuParticleQuadVertexCount);
    CHECK(sys.DrawIndirectArgs().instance_count == sys.LiveCount());
    CHECK(sys.DispatchIndirectArgs().group_x >= 1u);

    const auto particles = sys.ReadBuffer();
    REQUIRE(particles.size() == sys.LiveCount());
    CHECK(particles[0].pos_age.x == doctest::Approx(2.0f));
    CHECK(particles[0].pos_age.y == doctest::Approx(3.0f));
    CHECK(particles[0].pos_age.z == doctest::Approx(-1.0f));
    CHECK(sys.Soa().pos_x[0] == doctest::Approx(particles[0].pos_age.x));
    CHECK(sys.Soa().flags[0] == kGpuParticleFlagAlive);
}

TEST_CASE("gpu_particles: lifetime curves and flipbook progression") {
    GpuParticleSystem sys;
    sys.Reserve(32u);
    GpuEmitterPreset preset = MakeFireEmberEmitterPreset();
    preset.spawn_rate = 0.0f;
    preset.burst_count = 0u;
    preset.gravity = Vec3{0.0f};
    preset.drag = 0.0f;
    preset.flipbook = FlipbookDesc{2u, 2u, 4.0f, true};
    preset.size_curve = Curve4::Linear(1.0f, 3.0f);
    preset.emissive_curve = Curve4::Linear(2.0f, 10.0f);
    sys.SetPreset(preset);

    REQUIRE(sys.SpawnParticle(Vec3{0.0f}, Vec3{1.0f, 0.0f, 0.0f}, 1.0f));
    core::Xoshiro256PlusPlus rng{7u};
    sys.Step(0.5f, rng);
    REQUIRE(sys.LiveCount() == 1u);
    const GpuParticle& p = sys.ReadBuffer()[0];
    CHECK(p.size_emissive_frame_flags.x == doctest::Approx(2.0f));
    CHECK(p.size_emissive_frame_flags.y == doctest::Approx(6.0f));
    CHECK(p.size_emissive_frame_flags.z == doctest::Approx(2.0f));

    // Loop wraps after 4 frames (1.0s at 4 fps).
    sys.Step(0.4f, rng);
    REQUIRE(sys.LiveCount() == 1u);
    CHECK(sys.ReadBuffer()[0].size_emissive_frame_flags.z == doctest::Approx(3.0f));

    // Expiry removes particle and zeroes indirect instance_count.
    sys.Step(0.2f, rng);
    CHECK(sys.LiveCount() == 0u);
    CHECK(sys.DrawIndirectArgs().instance_count == 0u);
    CHECK(sys.DispatchIndirectArgs().group_x == 0u);
}

TEST_CASE("gpu_particles: SceneDepth bounce collision reflects velocity") {
    GpuParticleSystem sys;
    sys.Reserve(16u);
    GpuEmitterPreset preset{};
    preset.spawn_rate = 0.0f;
    preset.burst_count = 0u;
    preset.gravity = Vec3{0.0f, -10.0f, 0.0f};
    preset.restitution = 0.8f;
    preset.friction = 0.1f;
    preset.collision_thickness = 0.1f;
    sys.SetPreset(preset);

    const std::vector<f32> flat_floor(16u, 0.0f);
    const SceneDepthSurface depth{4u, 4u, flat_floor, Vec2{-10.0f, -10.0f}, Vec2{10.0f, 10.0f}};

    REQUIRE(sys.SpawnParticle(Vec3{0.0f, 0.25f, 0.0f}, Vec3{1.0f, -5.0f, 0.0f}, 2.0f));
    core::Xoshiro256PlusPlus rng{99u};
    sys.Step(0.1f, rng, &depth);

    REQUIRE(sys.LiveCount() == 1u);
    CHECK(sys.CollisionCount() == 1u);
    const GpuParticle& p = sys.ReadBuffer()[0];
    CHECK(p.pos_age.y >= 0.1f - 1e-4f);
    CHECK(p.vel_inv_life.y > 0.0f);
    CHECK((static_cast<u32>(p.size_emissive_frame_flags.w) & kGpuParticleFlagCollided) != 0u);
}

TEST_CASE("gpu_particles: zero steady-state allocations over 120 frames") {
    GpuParticleSystem sys;
    sys.Reserve(512u);
    GpuEmitterPreset preset = MakeSparkEmitterPreset();
    preset.spawn_rate = 120.0f;
    sys.SetPreset(preset);
    core::Xoshiro256PlusPlus rng{1234u};

    const std::vector<f32> floor_heights(16u, 0.0f);
    const SceneDepthSurface depth{4u, 4u, floor_heights, Vec2{-10.0f, -10.0f}, Vec2{10.0f, 10.0f}};

    for (u32 w = 0u; w < 4u; ++w) {
        sys.Step(1.0f / 60.0f, rng, &depth);
    }

    fixtures::AllocationCounter counter;
    for (u32 frame = 0u; frame < 120u; ++frame) {
        if (frame % 20u == 0u) sys.QueueBurst(8u);
        sys.Step(1.0f / 60.0f, rng, &depth);
    }
    const u64 allocs = counter.Finish();
    CHECK_MESSAGE(allocs == 0u, "GpuParticleSystem performed heap allocations in steady state");
}

} // namespace
