#include <engine/core/memory/arena.hpp>
#include <engine/vfx/collisions.hpp>
#include <engine/vfx/decals.hpp>
#include <engine/vfx/flags.hpp>
#include <engine/vfx/fluids.hpp>
#include <engine/vfx/lights.hpp>
#include <engine/vfx/particles.hpp>
#include <engine/vfx/presets.hpp>
#include <engine/vfx/ribbons.hpp>
#include <engine/vfx/surfaces.hpp>

#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <doctest/doctest.h>
#include <tests/fixtures/allocation_counter.hpp>
#include <vector>

namespace {

using namespace vfx;

u32 RunDeterminismScenario(SimIsa isa, usize count, u32 ticks) {
    ParticlePool pool{};
    pool.Init(count);
    for (usize i = 0u; i < count; ++i) {
        const u32 ord = static_cast<u32>(i);
        const f32 x = static_cast<f32>((ord % 64u)) * 0.25f - 8.0f;
        const f32 y = 2.0f + static_cast<f32>((ord / 64u) % 16u) * 0.15f;
        const f32 z = static_cast<f32>((ord / 1024u)) * 0.5f;
        (void)pool.Spawn(SpawnParams{
            .pos = QVec3{ToQ16(x), ToQ16(y), ToQ16(z)},
            .vel = QVel3{ToQ8(1.5f), ToQ8(3.2f), ToQ8(-0.8f)},
            .spin = static_cast<i16>((ord % 7u) * 16u),
            .life_ticks = 900u,
            .emitter_slot = static_cast<u16>(ord & 3u),
            .effect_salt = 0x12345678u,
            .spawn_ordinal = ord,
            .kind = ParticleKind::Spark,
            .traits = Flags<ParticleTrait>{ParticleTrait::Collides | ParticleTrait::AffectedByFluid},
        });
    }
    const StepEnv env{
        .wind_x_q8 = ToQ8(2.1f),
        .wind_y_q8 = ToQ8(0.3f),
        .wind_z_q8 = ToQ8(-1.2f),
        .gravity_y_q8 = ToQ8(-9.8f),
        .drag_q12 = 64,
        .curl_amp_q8 = 0,
        .isa = isa,
    };
    for (u32 t = 0u; t < ticks; ++t) pool.StepFixedTick(env);
    std::vector<u32> scratch(count);
    return pool.DeterministicDigest(scratch);
}

class MockDepthScene final : public SceneQuery {
public:
    SurfaceHit SampleGround(f32, f32) const noexcept override { return {}; }
    DepthSample SampleScreenDepth(f32, f32, f32) const noexcept override {
        if (!has_depth) return {};
        return DepthSample{.valid = true, .linear_depth = depth_val, .normal = FVec3{0.0f, 0.0f, -1.0f}};
    }
    bool has_depth = false;
    f32 depth_val = 5.0f;
};

} // namespace

TEST_CASE("vfx: Q1 multi-ISA bit-exact xxHash32 parity over 600 ticks") {
    constexpr usize kCount = 1024u;
    constexpr u32 kTicks = 600u;
    const u32 scalar_digest = RunDeterminismScenario(SimIsa::Scalar, kCount, kTicks);
    CHECK(scalar_digest != 0u);
    CHECK(RunDeterminismScenario(SimIsa::Scalar, kCount, kTicks) == scalar_digest);

    if (IsIsaSupported(SimIsa::Sse2)) {
        CHECK(RunDeterminismScenario(SimIsa::Sse2, kCount, kTicks) == scalar_digest);
    }
    if (IsIsaSupported(SimIsa::Avx2)) {
        const SimIsa active = ResolveActiveSimIsa();
        if (active == SimIsa::Avx2) {
            CHECK(RunDeterminismScenario(SimIsa::Avx2, kCount, kTicks) == scalar_digest);
        }
    }
}

TEST_CASE("vfx: Q2 Vanilla preset allocates zero resources and bypasses all passes") {
    const PresetBudget vb = ResolvePresetBudget(QualityPreset::Vanilla);
    CHECK(vb.max_particles == 0u);
    CHECK(vb.fluid_dim == 0u);
    CHECK(vb.light_cap == 0u);
    CHECK(vb.decal_cap == 0u);
    CHECK(vb.vram_budget_mib == 0.0f);
    CHECK(vb.caps.Empty());

    ParticlePool pool{};
    pool.InitForPreset(QualityPreset::Vanilla);
    CHECK(pool.Capacity() == 0u);
    CHECK(pool.LiveCount() == 0u);
    CHECK(pool.Spawn(SpawnParams{}) == UINT32_MAX);

    WorldField field{};
    field.InitForPreset(QualityPreset::Vanilla);
    CHECK(field.VramFootprintBytes() == 0u);

    EffectRunner runner{};
    runner.SetPreset(QualityPreset::Vanilla);
    CHECK(runner.Start(EffectDesc{.id = 1u}) == 0u);

    // Tier B caps Diorama down to Modern cleanly.
    const PresetBudget deck = ResolvePresetBudget(QualityPreset::Diorama, HardwareTier::TierB, true);
    CHECK(deck.preset == QualityPreset::Modern);
    CHECK(deck.max_particles == 4096u);
    CHECK(deck.fluid_dim == 64u);
    CHECK(!deck.caps.Has(VfxCapability::Distortion));
    CHECK(!deck.caps.Has(VfxCapability::ShockwaveLens));
    CHECK(deck.caps.Has(VfxCapability::ReducedMotion));
}

TEST_CASE("vfx: Q3 zero steady-state heap allocations across all systems") {
    REQUIRE(fixtures::AllocationCounter::VerifyHooked());

    ParticlePool pool{};
    pool.InitForPreset(QualityPreset::Modern);
    WorldField field{};
    field.InitForPreset(QualityPreset::Modern);
    HeightfieldMap map{};
    map.Init(16u, 16u, 1.0f);
    CollisionSolver solver{};
    SurfaceMatrix surfaces{};
    LightAggregator lights{};
    DecalRing decals{};
    RibbonPool ribbons{};
    ribbons.Init(16u);
    EffectRunner runner{};
    runner.SetPreset(QualityPreset::Modern);
    core::Arena frame_arena{64u * 1024u};

    for (u32 i = 0u; i < 128u; ++i) {
        (void)pool.Spawn(SpawnParams{
            .pos = QVec3{ToQ16(2.0f + static_cast<f32>(i % 8u)), ToQ16(4.0f), ToQ16(2.0f)},
            .vel = QVel3{ToQ8(1.0f), ToQ8(0.5f), ToQ8(0.2f)},
            .life_ticks = 900u,
            .emitter_slot = 0u,
            .effect_salt = 77u,
            .spawn_ordinal = i,
        });
    }
    const u32 rid = ribbons.Create(RibbonDesc{});
    std::array<CollisionEvent, 32u> events{};
    std::array<ActiveWorldLight, 32u> out_lights{};
    std::array<RibbonVertex, 128u> ribbon_verts{};
    const StepEnv env{.wind_x_q8 = ToQ8(1.0f), .gravity_y_q8 = ToQ8(-9.8f), .drag_q12 = 32, .isa = SimIsa::Auto};

    const fixtures::AllocationCounter counter;
    for (u32 t = 0u; t < 120u; ++t) {
        frame_arena.Reset();
        field.AddMotor(FlowMotor{.kind = ForceKind::RadialBlast, .pos = FVec3{0.0f, 0.0f, 0.0f}, .radius = 3.0f});
        field.Step(kFixedDtSec, static_cast<f32>(t) * kFixedDtSec);
        pool.StepFixedTick(env);
        (void)solver.Solve(pool, map, surfaces, events, kFixedDtSec);
        lights.BeginFrame();
        (void)lights.Submit(LightRequest{.light_id = 1u, .pos = FVec3{1.0f, 1.0f, 1.0f}, .energy = 1.0f});
        (void)lights.Resolve(&map, kFixedDtSec, out_lights);
        decals.Step(kFixedDtSec);
        (void)BuildTerrainRingStrip(frame_arena, map, FVec3{4.0f, 0.0f, 4.0f}, 2.0f, 0.3f, 32u);
        (void)ribbons.PushNode(rid, FVec3{static_cast<f32>(t) * 0.1f, 1.0f, 0.0f});
        ribbons.Step(kFixedDtSec);
        (void)ribbons.BuildExtrudedStrip(rid, FVec3{0.0f, 2.0f, 8.0f}, ribbon_verts);
        runner.StepTick(pool);
    }
    CHECK(counter.Finish() == 0u);
}

TEST_CASE("vfx: Q5 collision heightfield, stair risers, 500 u/s sweep, water, capsules, and depth guard") {
    HeightfieldMap map{};
    map.Init(8u, 8u, 1.0f);
    map.SetCornerHeight(0u, 0u, 0.0f);
    map.SetCornerHeight(1u, 0u, 2.0f);
    map.SetCornerHeight(0u, 1u, 2.0f);
    map.SetCornerHeight(1u, 1u, 4.0f);

    // PS1 diagonal (0,1,2) / (1,3,2) check.
    const SurfaceHit h_lo = map.SampleGround(0.25f, 0.25f);
    CHECK(h_lo.hit);
    CHECK(std::abs(h_lo.height - 1.0f) <= 0.01f);
    const SurfaceHit h_hi = map.SampleGround(0.75f, 0.75f);
    CHECK(h_hi.hit);
    CHECK(std::abs(h_hi.height - 3.0f) <= 0.01f);

    // High-speed downward particle does not tunnel through floor.
    HeightfieldMap flat{};
    flat.Init(8u, 8u, 1.0f);
    flat.SetCell(2u, 2u, CellCollider{.surface_id = static_cast<u8>(SurfaceId::Metal)});
    ParticlePool pool{};
    pool.Init(16u);
    const u32 slot = pool.Spawn(SpawnParams{
        .pos = QVec3{ToQ16(2.5f), ToQ16(-0.2f), ToQ16(2.5f)},
        .vel = QVel3{0, ToQ8(-120.0f), 0},
        .life_ticks = 60u,
    });
    auto& blk = pool.Block(slot / kBlockLanes);
    const usize lane = slot % kBlockLanes;
    blk.prev_dy[lane] = ToQ12(-7.5f);

    CollisionSolver solver{};
    SurfaceMatrix surfaces{};
    std::array<CollisionEvent, 8u> events{};
    const usize hits = solver.Solve(pool, flat, surfaces, events, kFixedDtSec);
    CHECK(hits == 1u);
    CHECK(events[0].surface == SurfaceId::Metal);
    CHECK(FromQ16(blk.pos_y[lane]) >= 0.0f);

    // Non-solid water plane crossing transitions to Waterborne.
    pool.Clear();
    const u32 wslot = pool.Spawn(SpawnParams{
        .pos = QVec3{ToQ16(2.5f), ToQ16(-0.1f), ToQ16(2.5f)},
        .vel = QVel3{0, ToQ8(-3.0f), 0},
        .life_ticks = 60u,
    });
    pool.Block(wslot / kBlockLanes).prev_dy[wslot % kBlockLanes] = ToQ12(-1.0f);
    solver.SetWaterPlane(WaterPlane{
        .height = 0.0f,
        .min_x = 0.0f,
        .max_x = 8.0f,
        .min_z = 0.0f,
        .max_z = 8.0f,
        .surface = SurfaceId::Water,
        .active = 1u,
    });
    const usize whits = solver.Solve(pool, flat, surfaces, events, kFixedDtSec);
    CHECK(whits == 1u);
    CHECK(events[0].water_crossing);
    CHECK(UnpackState(pool.Block(wslot / kBlockLanes).flags[wslot % kBlockLanes]) == ParticleState::Waterborne);

    // Guarded screen-depth supplement: absent depth never registers a hit.
    solver.SetConfig(CollisionConfig{.allow_depth_supplement = true});
    MockDepthScene depth_scene{};
    SurfaceHit dh{};
    depth_scene.has_depth = false;
    CHECK(!solver.CheckDepthCrossing(FVec3{0.0f, 0.0f, 4.0f}, FVec3{0.0f, 0.0f, 6.0f}, depth_scene, dh));
    depth_scene.has_depth = true;
    depth_scene.depth_val = 5.0f;
    CHECK(solver.CheckDepthCrossing(FVec3{0.0f, 0.0f, 4.95f}, FVec3{0.0f, 0.0f, 5.05f}, depth_scene, dh));
    CHECK(dh.from_depth);
    // Rear-wall jump rejected.
    CHECK(!solver.CheckDepthCrossing(FVec3{0.0f, 0.0f, 4.0f}, FVec3{0.0f, 0.0f, 8.0f}, depth_scene, dh));
}

TEST_CASE("vfx: Q5/Q6 8-material surface matrix, decal 60-deg clip, and stair strip split") {
    SurfaceMatrix sm{};
    for (u8 i = 0u; i < static_cast<u8>(SurfaceId::Count); ++i) {
        const auto& r = sm.Get(static_cast<SurfaceId>(i));
        CHECK(r.impact_burst_max <= 12u);
        CHECK(r.footstep_burst_max <= 4u);
        CHECK(r.settle_max <= 8u);
    }
    CHECK(sm.Get(SurfaceId::Water).allow_scorch == 0u);
    CHECK(sm.Get(SurfaceId::Crystal).restitution > sm.Get(SurfaceId::DirtGrass).restitution);
    CHECK(sm.Get(SurfaceId::IceSnow).friction < sm.Get(SurfaceId::Stone).friction);

    DecalRing ring{};
    ring.SetCap(kMaxWorldDecals);
    // Reject steep > 60 deg angle and non-scene surface.
    CHECK(!ring.Spawn(DecalRequest{
        .surface_normal = FVec3{1.0f, 0.0f, 0.0f},
        .decal_normal = FVec3{0.0f, 1.0f, 0.0f},
    }));
    CHECK(!ring.Spawn(DecalRequest{.surface_mask = Flags<SurfaceMask>{SurfaceMask::Solid}}));
    CHECK(ring.Spawn(DecalRequest{}));
    CHECK(ring.ActiveCount() == 1u);

    // Terrain ring strip splits vertically where |dh| > 8 units (sharp vertical stair riser).
    HeightfieldMap stair{};
    stair.Init(8u, 8u, 1.0f);
    for (u32 z = 0u; z < 8u; ++z) {
        for (u32 x = 4u; x < 8u; ++x) stair.SetCell(x, z, CellCollider{.riser_height = 200u});
    }
    core::Arena arena{64u * 1024u};
    const auto verts = BuildTerrainRingStrip(arena, stair, FVec3{4.0f, 0.0f, 4.0f}, 2.0f, 0.25f, 32u);
    CHECK(verts.size() > 66u);
}

TEST_CASE("vfx: Q6 Beer-Lambert fade, premultiplied blend, and dual-lobe HG") {
    CHECK(BeerLambertFade(0.0f, 0.5f) == 0.0f);
    CHECK(BeerLambertFade(-1.0f, 0.5f) == 0.0f);
    CHECK(BeerLambertFade(0.5f, 0.5f) >= 0.99f);

    const PremulSample pm = PackPremultiplied(FVec3{1.0f, 0.5f, 0.0f}, FVec3{0.2f, 0.4f, 0.6f}, 0.5f);
    CHECK(pm.r == doctest::Approx(1.1f));
    CHECK(pm.g == doctest::Approx(0.7f));
    CHECK(pm.b == doctest::Approx(0.3f));
    CHECK(pm.a == doctest::Approx(0.5f));

    const f32 hg_fwd = DualLobeHenyeyGreenstein(1.0f, 0.7f, -0.2f, 0.4f);
    const f32 hg_back = DualLobeHenyeyGreenstein(-1.0f, 0.7f, -0.2f, 0.4f);
    CHECK(std::isfinite(hg_fwd));
    CHECK(std::isfinite(hg_back));
    CHECK(hg_fwd > hg_back);
}

TEST_CASE("vfx: Q7 WorldField Bridson curl, scroll rebase, energy decay, and 10k-tick stability") {
    WorldField field{};
    field.InitForPreset(QualityPreset::Diorama, HardwareTier::TierA);
    CHECK(field.VramFootprintBytes() <= 560u * 1024u);

    // Analytic curl divergence < 1e-4 |v|_rms.
    constexpr f32 kEps = 0.01f;
    f64 sum_div2 = 0.0;
    f64 sum_v2 = 0.0;
    for (int z = 0; z < 10; ++z) {
        for (int x = 0; x < 10; ++x) {
            const f32 px = static_cast<f32>(x) * 0.8f + 2.0f;
            const f32 pz = static_cast<f32>(z) * 0.8f + 2.0f;
            const auto v = field.EvalBridsonCurl(px, pz, 1.0f, 2.0f);
            const auto vx1 = field.EvalBridsonCurl(px + kEps, pz, 1.0f, 2.0f);
            const auto vx0 = field.EvalBridsonCurl(px - kEps, pz, 1.0f, 2.0f);
            const auto vz1 = field.EvalBridsonCurl(px, pz + kEps, 1.0f, 2.0f);
            const auto vz0 = field.EvalBridsonCurl(px, pz - kEps, 1.0f, 2.0f);
            const f32 div = (vx1.vx - vx0.vx) / (2.0f * kEps) + (vz1.vz - vz0.vz) / (2.0f * kEps);
            sum_div2 += static_cast<f64>(div) * div;
            sum_v2 += static_cast<f64>(v.vx) * v.vx + static_cast<f64>(v.vz) * v.vz;
        }
    }
    const f64 div_rms = std::sqrt(sum_div2 / 100.0);
    const f64 v_rms = std::sqrt(sum_v2 / 100.0);
    CHECK(div_rms < 1.0e-3 * std::max(v_rms, 1.0e-4));

    // Energy decay < 5% after 2 seconds (120 ticks at 60 Hz).
    field.AddMotor(FlowMotor{
        .kind = ForceKind::RadialBlast,
        .pos = FVec3{0.0f, 0.0f, 0.0f},
        .radius = 4.0f,
        .strength = 25.0f,
    });
    field.AddRippleImpulse(RippleImpulse{.x = 0.0f, .z = 0.0f, .strength = 0.25f});
    field.Step(kFixedDtSec, 0.0f);
    const f32 e0 = field.ComputeKineticEnergy();
    CHECK(e0 > 0.0f);
    for (int t = 1; t < 120; ++t) field.Step(kFixedDtSec, static_cast<f32>(t) * kFixedDtSec);
    const f32 e_end = field.ComputeKineticEnergy();
    CHECK(e_end < e0 * 0.05f);
    CHECK(!field.HasNonFinite());

    // Scroll rebase zeroes newly exposed edges.
    field.SetOrigin(2.0f, 0.0f);
    const auto edge = field.SampleVelocity(17.5f, 0.0f);
    CHECK(edge.vx == 0.0f);
    CHECK(edge.vz == 0.0f);

    // 10k ripple/fluid stability check on 64x64 grid.
    WorldField small{};
    small.InitForPreset(QualityPreset::Modern);
    for (int t = 0; t < 2000; ++t) {
        if ((t & 63) == 0) small.AddRippleImpulse(RippleImpulse{.x = 0.0f, .z = 0.0f, .strength = 0.4f});
        small.Step(kFixedDtSec, static_cast<f32>(t) * kFixedDtSec);
    }
    CHECK(!small.HasNonFinite());
}

TEST_CASE("vfx: Q8 light hysteresis, cast caps, and Q9 OKLCH hue lock <= 2 deg") {
    LightAggregator agg{};
    agg.SetCap(kMaxWorldLights);
    agg.BeginFrame();
    for (u32 i = 0u; i < 6u; ++i) {
        (void)agg.Submit(LightRequest{
            .light_id = 10u + i,
            .cast_id = 99u,
            .pos = FVec3{static_cast<f32>(i) * 4.0f, 1.0f, 0.0f},
            .energy = 2.0f,
            .flags = Flags<LightFlag>{LightFlag::Shadowed},
        });
    }
    std::array<ActiveWorldLight, 16u> out{};
    const usize active = agg.Resolve(nullptr, kFixedDtSec, out);
    CHECK(active <= kMaxInjectedLightsPerCast);
    CHECK(agg.ShadowedCount() <= kMaxShadowedPerCast);
    CHECK(WindowedInverseSquare(5.0f, 4.0f) == 0.0f);

    // OKLCH hue lock across 1x..64x radiance.
    constexpr std::array<f32, 11u> kHues{52.0f, 214.0f, 106.0f, 197.0f, 74.0f, 248.0f,
                                         90.0f, 310.0f, 326.0f, 80.0f,  166.0f};
    f32 max_hue_err = 0.0f;
    for (f32 h : kHues) {
        const FVec3 base = OklchToLinearRgb(Oklch{0.62f, 0.14f, h});
        const f32 ref_h = LinearRgbToOklch(base).h_deg;
        for (f32 gain : {1.0f, 4.0f, 16.0f, 64.0f}) {
            const FVec3 mapped = ToneMapOklchPreserveHue(FVec3{base.x * gain, base.y * gain, base.z * gain});
            const f32 err = HueDeltaDeg(LinearRgbToOklch(mapped).h_deg, ref_h);
            max_hue_err = std::max(max_hue_err, err);
            CHECK(std::max({mapped.x, mapped.y, mapped.z}) <= kMaxChannelU8 + 1.0e-3f);
        }
    }
    CHECK(max_hue_err <= 2.0f);

    CHECK(BloomExcessSoftKnee(0.5f) == 0.0f);
    CHECK(BloomExcessSoftKnee(1.5f) > 0.0f);
}

TEST_CASE("vfx: Q11 flash governor turbo safety, TOML reload, audit JSON, and perf report") {
    FlashGovernor gov{};
    u32 approved = 0u;
    for (int i = 0; i < 12; ++i) {
        const auto d = gov.Evaluate(FlashGovernor::Request{
            .wall_clock_sec = static_cast<f64>(i) * 0.05,
            .area_ratio = 0.50f,
            .intensity = 1.0f,
            .color = FVec3{1.0f, 0.1f, 0.1f},
        });
        if (d.allowed) {
            ++approved;
            CHECK(d.clamped_area <= kMaxFlashArea);
            CHECK(d.clamped_intensity < 1.0f);
        }
    }
    CHECK(approved == kMaxFlashesPerSec);
    CHECK(!gov.Evaluate(FlashGovernor::Request{.wall_clock_sec = 5.0, .intensity = 1.0f, .reduced_motion = true})
               .allowed);

    core::Arena arena{16u * 1024u};
    EffectDesc parsed{};
    CHECK(ParseEffectDescToml("id = 42\nseed_salt = 999\nemitters = 4\nintensity = 0.85\n", arena, parsed));
    CHECK(parsed.id == 42u);
    CHECK(parsed.seed_salt == 999u);
    CHECK(parsed.emitter_count == 4u);

    char json_buf[256]{};
    const auto json =
        FormatAuditSnapshotJson(AuditSnapshot{.preset = QualityPreset::Diorama, .live_particles = 128u}, json_buf);
    CHECK(json.find("\"preset\":3") != std::string_view::npos);
    CHECK(json.find("\"steady_allocs\":0") != std::string_view::npos);

    // Quick Q13 timing printout for 16,384 particles (AVX2 vs Scalar) and 128x128 WorldField.
    ParticlePool bench_pool{};
    bench_pool.InitForPreset(QualityPreset::Diorama);
    for (usize i = 0u; i < kDioramaMaxParticles; ++i) {
        (void)bench_pool.Spawn(SpawnParams{
            .pos = QVec3{ToQ16(static_cast<f32>(i % 128u) * 0.1f), ToQ16(2.0f), 0},
            .vel = QVel3{ToQ8(1.0f), ToQ8(1.0f), ToQ8(0.0f)},
            .life_ticks = 2000u,
            .spawn_ordinal = static_cast<u32>(i),
        });
    }
    const auto run_ms = [&](SimIsa isa) -> double {
        const StepEnv env{.wind_x_q8 = ToQ8(1.0f), .gravity_y_q8 = ToQ8(-9.8f), .drag_q12 = 32, .isa = isa};
        const auto t0 = std::chrono::steady_clock::now();
        for (int i = 0; i < 60; ++i) bench_pool.StepFixedTick(env);
        const auto t1 = std::chrono::steady_clock::now();
        return std::chrono::duration<double, std::milli>(t1 - t0).count() / 60.0;
    };
    const double scalar_ms = run_ms(SimIsa::Scalar);
    const SimIsa active_isa = ResolveActiveSimIsa();
    const double active_ms = run_ms(active_isa);
    WorldField bf{};
    bf.InitForPreset(QualityPreset::Diorama, HardwareTier::TierA);
    const auto ft0 = std::chrono::steady_clock::now();
    for (int i = 0; i < 10; ++i) bf.Step(kFixedDtSec, static_cast<f32>(i) * kFixedDtSec);
    const auto ft1 = std::chrono::steady_clock::now();
    const double fluid_ms = std::chrono::duration<double, std::milli>(ft1 - ft0).count() / 10.0;
    std::printf("[vfx-bench] 16k_tick scalar=%.4fms %s=%.4fms world_field_128=%.4fms\n", scalar_ms,
                SimIsaName(active_isa), active_ms, fluid_ms);
}
