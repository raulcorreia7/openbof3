#include <engine/client/fluid_sim.hpp>

#include <cmath>
#include <doctest/doctest.h>
#include <fixtures/allocation_counter.hpp>

namespace {

using namespace client;
using namespace core;

TEST_CASE("fluid_sim: shallow water wave propagation, symmetry, normals, and foam") {
    ShallowWaterSim sim;
    sim.Resize(32u, 32u, 1.0f);
    sim.AddImpulse(16u, 16u, 2.0f, 2u);
    const f32 initial_vol = sim.TotalVolume();
    CHECK(initial_vol > 0.0f);

    for (u32 i = 0u; i < 12u; ++i) {
        sim.Step(1.0f / 60.0f, 6.0f, 0.998f);
    }

    // Wave propagated outward symmetrically around (16, 16).
    CHECK(sim.HeightAt(19u, 16u) == doctest::Approx(sim.HeightAt(13u, 16u)));
    CHECK(sim.HeightAt(16u, 19u) == doctest::Approx(sim.HeightAt(16u, 13u)));
    CHECK(std::abs(sim.HeightAt(19u, 16u)) > 1e-4f);

    // Normals remain unit length and finite; foam stays within [0, 1].
    f32 max_foam = 0.0f;
    for (u32 y = 0u; y < sim.Height(); ++y) {
        for (u32 x = 0u; x < sim.Width(); ++x) {
            const Vec3 n = sim.NormalAt(x, y);
            const f32 len = math::Length(n);
            CHECK(len == doctest::Approx(1.0f).epsilon(1e-3f));
            CHECK(n.y > 0.0f);
            const f32 f = sim.FoamAt(x, y);
            CHECK(f >= 0.0f);
            CHECK(f <= 1.0f);
            max_foam = std::max(max_foam, f);
        }
    }
    CHECK(max_foam > 0.0f);
    // Damped wave preserves approximate sign/magnitude without blowing up.
    CHECK(std::isfinite(sim.TotalVolume()));
    CHECK(sim.PeakAbsHeight() < 5.0f);
}

TEST_CASE("fluid_sim: eulerian stable fluids divergence projection and advection") {
    EulerianFluidSim sim;
    sim.Resize(24u, 24u);
    // Apply a smooth 3x3 jet impulse so collocated central-difference divergence measures cleanly.
    for (u32 dy = 0u; dy < 3u; ++dy) {
        for (u32 dx = 0u; dx < 3u; ++dx) {
            sim.AddForce(11u + dx, 11u + dy, 10.0f, 3.0f);
            sim.AddDensity(11u + dx, 11u + dy, 4.0f);
        }
    }

    const f32 div_before = sim.MaxAbsDivergence();
    CHECK(div_before > 1.0f);

    sim.Step(0.05f, 48u);
    const f32 div_after = sim.MaxAbsDivergence();
    CHECK(div_after < div_before * 0.25f);
    CHECK(std::isfinite(sim.TotalDensity()));
    CHECK(sim.TotalDensity() > 0.0f);
    // Advected density spread to neighboring cells.
    CHECK(sim.Density(13u, 12u) > 0.0f);
}

TEST_CASE("fluid_sim: smoke and fire buoyancy, combustion, and blackbody HDR ramp") {
    const Vec3 cool = BlackbodyKelvinToLinearRgb(1500.0f, 1.0f);
    const Vec3 mid = BlackbodyKelvinToLinearRgb(6500.0f, 1.0f);
    const Vec3 hot = BlackbodyKelvinToLinearRgb(10000.0f, 1.0f);
    CHECK(cool.x > cool.z);
    CHECK(hot.z > cool.z);
    CHECK(mid.x > 0.5f);
    CHECK(mid.y > 0.5f);
    CHECK(mid.z > 0.5f);
    CHECK(hot.x > 1.0f); // HDR output exceeds 1.0 for bloom/GI.

    SmokeFireSim sim;
    sim.Resize(24u, 32u);
    for (u32 dx = 0u; dx < 3u; ++dx) {
        sim.InjectSource(11u + dx, 4u, 2.0f, 2400.0f, 0.2f);
        sim.InjectSource(11u + dx, 5u, 2.0f, 2400.0f, 0.2f);
    }
    const f32 initial_y = sim.MeanTemperatureYWeighted();
    const f32 initial_soot = sim.TotalSoot();

    SmokeFireParams params{};
    params.buoyancy_alpha = 0.02f;
    params.emission_gain = 6.0f;
    for (u32 i = 0u; i < 12u; ++i) {
        sim.Step(0.04f, params);
    }

    CHECK(sim.TotalSoot() > initial_soot);
    CHECK(sim.MeanTemperatureYWeighted() > initial_y);
    CHECK(sim.PeakEmissionLuminance() > 1.0f);
}

TEST_CASE("fluid_sim: zero steady-state allocations across all fluid solvers") {
    ShallowWaterSim water;
    water.Resize(16u, 16u);
    water.AddImpulse(8u, 8u, 1.0f);

    EulerianFluidSim euler;
    euler.Resize(16u, 16u);
    euler.AddForce(8u, 8u, 5.0f, 2.0f);
    euler.AddDensity(8u, 8u, 1.0f);

    SmokeFireSim smoke;
    smoke.Resize(16u, 16u);
    smoke.InjectSource(8u, 3u, 1.0f, 1600.0f, 0.1f);

    fixtures::AllocationCounter counter;
    for (u32 frame = 0u; frame < 60u; ++frame) {
        water.Step(1.0f / 60.0f);
        euler.Step(1.0f / 60.0f, 8u);
        smoke.Step(1.0f / 60.0f, SmokeFireParams{.jacobi_iters = 8u});
    }
    const u64 allocs = counter.Finish();
    CHECK_MESSAGE(allocs == 0u, "Fluid solvers performed heap allocations in steady state");
}

} // namespace
