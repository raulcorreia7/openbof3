#include <engine/client/interpolation.hpp>
#include <engine/client/ui.hpp>
#include <engine/core/clock.hpp>
#include <engine/core/memory/arena.hpp>
#include <engine/rhi/rhi.hpp>
#include <engine/sim/world.hpp>

#include <array>
#include <chrono>
#include <cmath>
#include <doctest/doctest.h>
#include <iostream>
#include <limits>
#include <numbers>
#include <stdexcept>
#include <vector>

namespace {

using namespace client;
using namespace core;
using namespace sim;

void RunInterpolationProfile(u32 sim_hz, u32 present_hz) {
    SimWorld world;
    auto& reg = world.Registry();

    const entt::entity mover = reg.create();
    reg.emplace<Transform>(mover, Transform{Vec3{0.0f, 0.0f, 0.0f}});
    CapturePrevTransforms(reg);

    const auto sim_step = std::chrono::nanoseconds(1'000'000'000LL / sim_hz);
    const auto present_step = std::chrono::nanoseconds(1'000'000'000LL / present_hz);
    FixedStepClock clock{sim_step};

    core::FrameArena arena{usize{256} * 1024u, usize{64} * 1024u};
    f32 last_x = -1.0f;

    // 1. Continuous smooth motion over multiple sim ticks: position.x must advance monotonically!
    const u32 total_frames = std::max(12u, (present_hz / std::max(1u, sim_hz)) * 2u + 2u);
    for (u32 frame = 0; frame < total_frames; ++frame) {
        arena.swap(false);
        const u64 steps = clock.Advance(present_step);
        for (u64 s = 0; s < steps; ++s) {
            CapturePrevTransforms(reg);
            reg.get<Transform>(mover).position.x += 10.0f;
        }
        const f64 alpha = static_cast<f64>(clock.Remainder().count()) / static_cast<f64>(clock.StepDuration().count());
        const auto presented = PresentInterpolated(reg, alpha, arena.Current());
        REQUIRE_MESSAGE(presented.size() == 1u, "expected 1 presented entity");
        const f32 x = presented[0].second.position.x;
        REQUIRE_MESSAGE(x >= last_x - 1e-4f, "interpolated x moved backwards during continuous motion");
        last_x = x;
    }
    REQUIRE_MESSAGE(last_x > 0.0f, "entity did not advance during interpolated simulation");

    // 2. Teleported camera/entity cut: instant snap to x = 1000.0 with ZERO intermediate warp-smear!
    CapturePrevTransforms(reg);
    reg.get<Transform>(mover).position.x = 1000.0f;
    reg.emplace_or_replace<Teleported>(mover);

    // Sample at mid-step alpha = 0.25 -> must snap directly to 1000.0 (not 0.25 * 1000)!
    arena.swap(false);
    const auto snapped = PresentInterpolated(reg, 0.25, arena.Current(), true);
    REQUIRE_MESSAGE(std::abs(snapped[0].second.position.x - 1000.0f) < 1e-4f,
                    "Teleported entity exhibited warp-smear instead of instant snap");
    REQUIRE_MESSAGE(!reg.all_of<Teleported>(mover), "Teleported tag was not cleared after presentation snapshot");

    // 3. Subsequent movement after teleport resumes smooth interpolation cleanly!
    CapturePrevTransforms(reg);
    reg.get<Transform>(mover).position.x = 1020.0f;
    arena.swap(false);
    const auto resumed = PresentInterpolated(reg, 0.5, arena.Current(), true);
    REQUIRE_MESSAGE(std::abs(resumed[0].second.position.x - 1010.0f) < 1e-4f,
                    "post-teleport interpolation did not resume smoothly");
}

} // namespace

TEST_CASE("interpolation_test: 30Hz_to_120Hz") {
    RunInterpolationProfile(30u, 120u);
}

TEST_CASE("interpolation_test: 60Hz_to_240Hz") {
    RunInterpolationProfile(60u, 240u);
}

TEST_CASE("interpolation_test: camera_fixed_clock_late_latch_and_arena_ui") {
    using namespace client;
    using namespace sim;

    // 1. Camera shortest-arc yaw interpolation & teleport snap
    const CameraState prev{Vec3{0.0f, 0.0f, 0.0f}, 3.0f, 0.5f, 10.0f};
    const CameraState curr{Vec3{10.0f, 2.0f, 4.0f}, -3.0f, 0.7f, 14.0f};
    const CameraState mid = InterpolateCamera(prev, curr, false, 0.5f);
    CHECK(std::abs(mid.position.x - 5.0f) < 1e-4f);
    CHECK(std::abs(mid.distance - 12.0f) < 1e-4f);
    const CameraState snapped = InterpolateCamera(prev, curr, true, 0.25f);
    CHECK(std::abs(snapped.position.x - 10.0f) < 1e-4f);

    // 2. Decoupled high-Hz FixedTimestepClock (120Hz presentation of 60Hz sim)
    FixedTimestepClock clock{1.0 / 60.0, 4u};
    const auto r1 = clock.Advance(1.0 / 120.0);
    CHECK(r1.sim_ticks == 0u);
    CHECK(std::abs(r1.alpha - 0.5) < 1e-3);
    const auto r2 = clock.Advance(1.0 / 120.0);
    CHECK(r2.sim_ticks == 1u);
    CHECK(r2.alpha < 1e-3);

    // 3. LateLatchInput (bypassed in deterministic mode, latches freshest in fluid mode)
    LateLatchInput latch;
    latch.Publish(HostInputRight, HostInputConfirm);
    const InputSnapshot det = latch.Latch(false, InputSnapshot{HostInputLeft, 0u});
    CHECK(det.held_mask == HostInputLeft);
    CHECK(det.pressed_mask == 0u);
    const InputSnapshot fluid = latch.Latch(true, InputSnapshot{HostInputLeft, 0u});
    CHECK(fluid.held_mask == HostInputRight);
    CHECK(fluid.pressed_mask == HostInputConfirm);

    // 4. ArenaUIDrawList backed by FrameArena
    core::FrameArena arena{usize{1024} * 1024, usize{64} * 1024};
    ArenaUIDrawList ui{arena.Current(), 512u};
    for (u32 i = 0; i < 64u; ++i) {
        CHECK(ui.PushQuad(UIDrawQuad{{static_cast<f32>(i), 0.0f, 10.0f, 10.0f}, {1, 1, 1, 1}, 1u, 0u}));
    }
    CHECK(ui.Count() == 64u);

    // 5. RHI coalesced upload batching + content-hash deduplication
    rhi::Device dev;
    const auto tex = dev.CreateTexture({16u, 16u, 1u, rhi::TextureFormat::RGBA8Unorm, "dedup", false, true});
    const auto vb = dev.CreateBuffer({256u, 16u, "vb", rhi::BufferUsage::Vertex});
    std::vector<byte> pixels(16u * 16u * 4u, byte{0xAB});
    std::vector<byte> verts(256u, byte{0x12});

    dev.ResetUploadStats();
    dev.BeginUploadBatch();
    CHECK(dev.UploadTextureRgba8(tex, pixels));
    CHECK(dev.UploadBuffer(vb, verts));
    CHECK(dev.EndUploadBatch());
    const auto st1 = dev.GetUploadStats();
    CHECK(st1.staging_submits == 1u);
    CHECK(st1.texture_uploads == 1u);
    CHECK(st1.buffer_uploads == 1u);

    // Identical re-uploads are deduplicated (0 staging submits)
    dev.BeginUploadBatch();
    CHECK(dev.UploadTextureRgba8(tex, pixels));
    CHECK(dev.UploadBuffer(vb, verts));
    CHECK(dev.EndUploadBatch());
    const auto st2 = dev.GetUploadStats();
    CHECK(st2.staging_submits == 1u);
    CHECK(st2.uploads_skipped_dedup == 2u);

    dev.DestroyBuffer(vb);
    dev.DestroyTexture(tex);
}

TEST_CASE("interpolation_test: vsync_jitter_snap_60Hz") {
    FixedTimestepClock clock{1.0 / 60.0, 4u};
    constexpr std::array<f64, 12> kJitterSec = {
        0.00020, -0.00020, 0.00018, -0.00019, 0.00024, -0.00024,
        0.00010, -0.00015, 0.00021, -0.00012, 0.00005, -0.00022,
    };

    for (const f64 jitter : kJitterSec) {
        const auto res = clock.Advance((1.0 / 60.0) + jitter);
        CHECK(res.sim_ticks == 1u);
        CHECK(std::isfinite(res.alpha));
        CHECK(res.alpha == doctest::Approx(0.0).epsilon(1e-9));
        CHECK(clock.Alpha() == doctest::Approx(0.0).epsilon(1e-9));
    }
}

TEST_CASE("interpolation_test: hfr_monotonic_presentation_120_to_240Hz") {
    constexpr std::array<u32, 5> kPresentRates = {120u, 144u, 165u, 180u, 240u};
    constexpr f64 kSimDt = 1.0 / 60.0;
    constexpr f32 kStepX = 6.0f;

    for (const u32 present_hz : kPresentRates) {
        CAPTURE(present_hz);
        FixedTimestepClock clock{kSimDt, 6u};
        const f64 present_dt = 1.0 / static_cast<f64>(present_hz);

        sim::PrevTransform prev{Vec3{0.0f, 0.0f, 0.0f}, Quat{1.0f, 0.0f, 0.0f, 0.0f}, Vec3{1.0f, 1.0f, 1.0f}};
        sim::Transform curr{Vec3{kStepX, 0.0f, 0.0f}, Quat{1.0f, 0.0f, 0.0f, 0.0f}, Vec3{1.0f, 1.0f, 1.0f}};

        f64 last_alpha = -1.0;
        f32 last_x = -1.0f;
        u32 total_ticks = 0u;

        for (u32 frame = 0u; frame < present_hz; ++frame) {
            const auto res = clock.Advance(present_dt);
            CHECK(std::isfinite(res.alpha));
            CHECK(res.alpha >= 0.0);
            CHECK(res.alpha <= 1.0);
            if (res.sim_ticks == 0u) {
                CHECK(res.alpha > last_alpha);
            } else {
                for (u32 t = 0u; t < res.sim_ticks; ++t) {
                    prev.position = curr.position;
                    curr.position.x += kStepX;
                }
                total_ticks += res.sim_ticks;
            }
            const auto pose = InterpolateTransform(prev, curr, false, static_cast<f32>(res.alpha));
            CHECK(std::isfinite(pose.position.x));
            CHECK(pose.position.x >= last_x);
            last_x = pose.position.x;
            last_alpha = res.alpha;
        }
        CHECK(total_ticks >= 59u);
        CHECK(total_ticks <= 61u);
    }

    // Exact 3 * (1 / 180) boundary must produce 1 tick with zero residual drift.
    FixedTimestepClock clock180{kSimDt, 4u};
    CHECK(clock180.Advance(1.0 / 180.0).sim_ticks == 0u);
    CHECK(clock180.Advance(1.0 / 180.0).sim_ticks == 0u);
    const auto tick3 = clock180.Advance(1.0 / 180.0);
    CHECK(tick3.sim_ticks == 1u);
    CHECK(tick3.alpha == doctest::Approx(0.0).epsilon(1e-9));
}

TEST_CASE("interpolation_test: non_finite_alpha_and_antipodal_quat") {
    const sim::PrevTransform prev{Vec3{2.0f, 3.0f, 4.0f}, Quat{1.0f, 0.0f, 0.0f, 0.0f}, Vec3{1.0f, 1.0f, 1.0f}};
    const sim::Transform curr{Vec3{10.0f, 11.0f, 12.0f}, Quat{0.0f, 1.0f, 0.0f, 0.0f}, Vec3{2.0f, 2.0f, 2.0f}};
    const CameraState cam_prev{Vec3{1.0f, 2.0f, 3.0f}, 0.5f, 0.2f, 5.0f, Vec3{0.5f, -0.5f, 0.25f}};
    const CameraState cam_curr{Vec3{9.0f, 6.0f, 7.0f}, 1.5f, 0.4f, 9.0f, Vec3{2.5f, 1.5f, -0.75f}};

    constexpr std::array<f32, 3> kBadAlphas = {
        std::numeric_limits<f32>::quiet_NaN(),
        std::numeric_limits<f32>::infinity(),
        -std::numeric_limits<f32>::infinity(),
    };

    for (const f32 bad : kBadAlphas) {
        const auto pose = InterpolateTransform(prev, curr, false, bad);
        CHECK(std::isfinite(pose.position.x));
        CHECK(std::isfinite(pose.rotation.w));
        CHECK(std::isfinite(pose.scale.x));
        CHECK(pose.position.x == doctest::Approx(prev.position.x));

        const auto snapped_pose = InterpolateTransform(prev, curr, true, bad);
        CHECK(snapped_pose.position.x == doctest::Approx(curr.position.x));

        const auto cam = InterpolateCamera(cam_prev, cam_curr, false, bad);
        CHECK(std::isfinite(cam.position.x));
        CHECK(std::isfinite(cam.yaw_rad));
        CHECK(std::isfinite(cam.pan_offset.x));
        CHECK(cam.position.x == doctest::Approx(cam_prev.position.x));
        CHECK(cam.pan_offset.x == doctest::Approx(cam_prev.pan_offset.x));

        const auto snapped_cam = InterpolateCamera(cam_prev, cam_curr, true, bad);
        CHECK(snapped_cam.position.x == doctest::Approx(cam_curr.position.x));
        CHECK(snapped_cam.pan_offset.x == doctest::Approx(cam_curr.pan_offset.x));
    }

    // Antipodal quaternions q and -q represent the same orientation: mid-slerp must not flip 360 degrees.
    const Quat q = math::Normalize(Quat{0.8f, 0.2f, 0.4f, -0.1f});
    const sim::PrevTransform p_anti{Vec3{0.0f}, q, Vec3{1.0f}};
    const sim::Transform c_anti{Vec3{0.0f}, -q, Vec3{1.0f}};
    const auto mid_anti = InterpolateTransform(p_anti, c_anti, false, 0.5f);
    CHECK(std::isfinite(mid_anti.rotation.w));
    CHECK(std::abs(math::Dot(q, mid_anti.rotation)) > 0.9999f);
}

TEST_CASE("interpolation_test: camera_multiturn_yaw_and_pan_offset") {
    constexpr f32 kPi = std::numbers::pi_v<f32>;
    constexpr f32 kDegToRad = kPi / 180.0f;

    // 350 deg -> 10 deg takes +20 deg shortest arc across 0/360 seam.
    const CameraState prev_deg{Vec3{0.0f}, 350.0f * kDegToRad, 0.1f, 8.0f, Vec3{0.0f, 1.0f, 2.0f}};
    const CameraState curr_deg{Vec3{4.0f}, 10.0f * kDegToRad, 0.5f, 12.0f, Vec3{2.0f, 5.0f, -2.0f}};
    const CameraState mid_deg = InterpolateCamera(prev_deg, curr_deg, false, 0.5f);
    CHECK(std::remainder(mid_deg.yaw_rad, 2.0f * kPi) == doctest::Approx(0.0f).epsilon(1e-4f));
    CHECK(mid_deg.pan_offset.x == doctest::Approx(1.0f));
    CHECK(mid_deg.pan_offset.y == doctest::Approx(3.0f));
    CHECK(mid_deg.pan_offset.z == doctest::Approx(0.0f));

    // Multi-turn wraparound: 3*pi + 0.1 -> -pi - 0.1 has shortest delta -0.2 rad.
    const CameraState prev_mt{Vec3{0.0f}, 3.0f * kPi + 0.1f, 0.0f, 5.0f, Vec3{-1.0f, 0.0f, 0.0f}};
    const CameraState curr_mt{Vec3{0.0f}, -kPi - 0.1f, 0.0f, 5.0f, Vec3{3.0f, 0.0f, 0.0f}};
    const CameraState mid_mt = InterpolateCamera(prev_mt, curr_mt, false, 0.5f);
    CHECK(mid_mt.yaw_rad == doctest::Approx(3.0f * kPi).epsilon(1e-4f));
    CHECK(mid_mt.pan_offset.x == doctest::Approx(1.0f));

    // Teleport snaps pan_offset and yaw immediately.
    const CameraState snap = InterpolateCamera(prev_mt, curr_mt, true, 0.25f);
    CHECK(snap.yaw_rad == doctest::Approx(curr_mt.yaw_rad));
    CHECK(snap.pan_offset.x == doctest::Approx(curr_mt.pan_offset.x));
}

TEST_CASE("interpolation_test: 30Hz_to_360Hz_se3_orbit_cut_epoch_and_discrete_sprite_cel") {
    RunInterpolationProfile(30u, 360u);

    // 1. True SE(3) spherical orbit-arc quaternion SLERP around target:
    //    90 deg orbit at radius R = 10 around target (2, 1, -3) maintains EXACT radius 10 at every alpha (no chord
    //    shrinkage / 1/w breathing).
    const Vec3 pivot{2.0f, 1.0f, -3.0f};
    constexpr f32 kRadius = 10.0f;
    constexpr f32 kHalfPi = std::numbers::pi_v<f32> * 0.5f;
    CameraState orbit_prev{};
    orbit_prev.target = pivot;
    orbit_prev.position = pivot + Vec3{kRadius, 0.0f, 0.0f};
    orbit_prev.distance = kRadius;
    orbit_prev.orientation = Quat{1.0f, 0.0f, 0.0f, 0.0f};
    orbit_prev.cut_epoch = 1u;
    orbit_prev.use_orbit_se3 = true;

    CameraState orbit_curr = orbit_prev;
    orbit_curr.position = pivot + Vec3{0.0f, 0.0f, kRadius};
    orbit_curr.orientation = Quat{std::cos(kHalfPi * 0.5f), 0.0f, std::sin(kHalfPi * 0.5f), 0.0f};

    for (const f32 alpha : {0.0f, 0.25f, 0.5f, 0.75f, 1.0f}) {
        const CameraState cam = InterpolateCamera(orbit_prev, orbit_curr, false, alpha);
        const f32 actual_radius = math::Length(cam.position - cam.target);
        CHECK(actual_radius == doctest::Approx(kRadius).epsilon(1e-4f));
    }

    // 2. cut_epoch increment forces instant snap even when teleported == false.
    CameraState cut_curr = orbit_curr;
    cut_curr.target = Vec3{50.0f, 0.0f, 50.0f};
    cut_curr.position = Vec3{60.0f, 0.0f, 50.0f};
    cut_curr.cut_epoch = 2u;
    const CameraState snapped = InterpolateCamera(orbit_prev, cut_curr, false, 0.25f);
    CHECK(snapped.position.x == doctest::Approx(60.0f));
    CHECK(snapped.target.x == doctest::Approx(50.0f));
    CHECK(snapped.cut_epoch == 2u);

    // 3. Discrete sprite cel flips: smooth position, discrete cel_index/flip_x.
    const SpriteCelState cel_prev{Vec3{0.0f, 0.0f, 0.0f}, Vec2{1.0f, 1.0f}, 3u, false, false, 7u};
    const SpriteCelState cel_curr{Vec3{10.0f, 0.0f, 0.0f}, Vec2{2.0f, 2.0f}, 4u, true, false, 7u};
    const SpriteCelState cel_mid = InterpolateSpriteCel(cel_prev, cel_curr, false, 0.5f);
    CHECK(cel_mid.position.x == doctest::Approx(5.0f));
    CHECK(cel_mid.cel_index == 3u);
    CHECK_FALSE(cel_mid.flip_x);

    const SpriteCelState cel_end = InterpolateSpriteCel(cel_prev, cel_curr, false, 1.0f);
    CHECK(cel_end.position.x == doctest::Approx(10.0f));
    CHECK(cel_end.cel_index == 4u);
    CHECK(cel_end.flip_x);

    SpriteCelState cel_cut = cel_curr;
    cel_cut.cut_epoch = 8u;
    const SpriteCelState cel_snapped = InterpolateSpriteCel(cel_prev, cel_cut, false, 0.1f);
    CHECK(cel_snapped.position.x == doctest::Approx(10.0f));
    CHECK(cel_snapped.cel_index == 4u);
    CHECK(cel_snapped.flip_x);
}

TEST_CASE("interpolation_test: hor_plus_viewport_projection_and_visibility") {
    constexpr f32 kBaseVfov = std::numbers::pi_v<f32> / 3.0f; // 60 deg
    constexpr std::array<std::pair<u32, u32>, 8> kAspects = {{
        {1080u, 1920u}, // 9:16 portrait
        {1080u, 1080u}, // 1:1 square
        {1280u, 960u},  // 4:3
        {1280u, 800u},  // 16:10
        {1920u, 1080u}, // 16:9
        {2520u, 1080u}, // 21:9
        {3840u, 1080u}, // 32:9
        {5760u, 1080u}, // 48:9
    }};

    f32 prev_hfov = 0.0f;
    f32 prev_world_margin_x = 0.0f;
    constexpr f32 kDepth = 10.0f;

    for (const auto& [w, h] : kAspects) {
        CAPTURE(w);
        CAPTURE(h);
        const auto proj = ComputeViewportProjection(w, h, kBaseVfov);
        const f32 expected_aspect = static_cast<f32>(w) / static_cast<f32>(h);
        CHECK(proj.aspect_ratio == doctest::Approx(expected_aspect));
        CHECK(proj.vertical_fov_rad == doctest::Approx(kBaseVfov));
        CHECK(proj.horizontal_fov_rad > prev_hfov);
        CHECK(proj.guard_band_margin_x == doctest::Approx(0.1f));
        CHECK(proj.guard_band_margin_y == doctest::Approx(0.1f));

        const f32 bare_half_width = kDepth * std::tan(0.5f * proj.horizontal_fov_rad);
        const f32 world_margin_x = bare_half_width * proj.guard_band_margin_x;
        CHECK(world_margin_x > prev_world_margin_x);

        // Sphere just inside the fractional guard band stays visible across every aspect.
        const Vec3 edge_pos{bare_half_width * 1.05f, 0.0f, -kDepth};
        ViewportProjection no_guard = proj;
        no_guard.guard_band_margin_x = 0.0f;
        no_guard.guard_band_margin_y = 0.0f;
        CHECK(!IsSphereVisible(no_guard, edge_pos, 0.01f));
        CHECK(IsSphereVisible(proj, edge_pos, 0.01f));

        // Far off-screen sphere, sphere behind camera, and sphere beyond far plane are culled.
        CHECK(!IsSphereVisible(proj, Vec3{bare_half_width * 2.0f, 0.0f, -kDepth}, 0.2f));
        CHECK(!IsSphereVisible(proj, Vec3{0.0f, 0.0f, 5.0f}, 0.5f));
        CHECK(!IsSphereVisible(proj, Vec3{0.0f, 0.0f, -2000.0f}, 1.0f));

        prev_hfov = proj.horizontal_fov_rad;
        prev_world_margin_x = world_margin_x;
    }

    // Zero viewport dimensions fall back safely to kBaseAspectRatio without NaN or division by zero.
    const auto p_zero = ComputeViewportProjection(0u, 0u, kBaseVfov);
    CHECK(std::isfinite(p_zero.aspect_ratio));
    CHECK(p_zero.aspect_ratio == doctest::Approx(kBaseAspectRatio));
    CHECK(std::isfinite(p_zero.horizontal_fov_rad));
}
