#include <engine/base/arena.hpp>
#include <engine/base/clock.hpp>
#include <engine/client/interpolation.hpp>
#include <engine/client/ui.hpp>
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

void run_interpolation_profile(u32 sim_hz, u32 present_hz) {
    SimWorld world;
    auto& reg = world.registry();

    const entt::entity mover = reg.create();
    reg.emplace<Transform>(mover, Transform{Vec3{0.0f, 0.0f, 0.0f}});
    capture_prev_transforms(reg);

    const auto sim_step = std::chrono::nanoseconds(1'000'000'000LL / sim_hz);
    const auto present_step = std::chrono::nanoseconds(1'000'000'000LL / present_hz);
    FixedStepClock clock{sim_step};

    std::vector<std::pair<entt::entity, InterpolatedTransform>> presented;
    f32 last_x = -1.0f;

    // 1. Continuous smooth motion over 12 presentation frames: position.x must advance monotonically!
    for (u32 frame = 0; frame < 12; ++frame) {
        const u64 steps = clock.advance(present_step);
        for (u64 s = 0; s < steps; ++s) {
            capture_prev_transforms(reg);
            reg.get<Transform>(mover).position.x += 10.0f;
        }
        const f64 alpha = static_cast<f64>(clock.remainder().count()) / static_cast<f64>(clock.step_duration().count());
        present_interpolated(reg, alpha, presented);
        REQUIRE_MESSAGE(presented.size() == 1u, "expected 1 presented entity");
        const f32 x = presented[0].second.position.x;
        REQUIRE_MESSAGE(x >= last_x - 1e-4f, "interpolated x moved backwards during continuous motion");
        last_x = x;
    }
    REQUIRE_MESSAGE(last_x > 0.0f, "entity did not advance during interpolated simulation");

    // 2. Teleported camera/entity cut: instant snap to x = 1000.0 with ZERO intermediate warp-smear!
    capture_prev_transforms(reg);
    reg.get<Transform>(mover).position.x = 1000.0f;
    reg.emplace_or_replace<Teleported>(mover);

    // Sample at mid-step alpha = 0.25 -> must snap directly to 1000.0 (not 0.25 * 1000)!
    present_interpolated(reg, 0.25, presented, true);
    REQUIRE_MESSAGE(std::abs(presented[0].second.position.x - 1000.0f) < 1e-4f,
                    "Teleported entity exhibited warp-smear instead of instant snap");
    REQUIRE_MESSAGE(!reg.all_of<Teleported>(mover), "Teleported tag was not cleared after presentation snapshot");

    // 3. Subsequent movement after teleport resumes smooth interpolation cleanly!
    capture_prev_transforms(reg);
    reg.get<Transform>(mover).position.x = 1020.0f;
    present_interpolated(reg, 0.5, presented, true);
    REQUIRE_MESSAGE(std::abs(presented[0].second.position.x - 1010.0f) < 1e-4f,
                    "post-teleport interpolation did not resume smoothly");
}

} // namespace

TEST_CASE("interpolation_test: 30Hz_to_120Hz") {
    run_interpolation_profile(30u, 120u);
}

TEST_CASE("interpolation_test: 60Hz_to_240Hz") {
    run_interpolation_profile(60u, 240u);
}

TEST_CASE("interpolation_test: camera_fixed_clock_late_latch_and_arena_ui") {
    using namespace client;
    using namespace sim;

    // 1. Camera shortest-arc yaw interpolation & teleport snap
    const CameraState prev{Vec3{0.0f, 0.0f, 0.0f}, 3.0f, 0.5f, 10.0f};
    const CameraState curr{Vec3{10.0f, 2.0f, 4.0f}, -3.0f, 0.7f, 14.0f};
    const CameraState mid = interpolate_camera(prev, curr, false, 0.5f);
    CHECK(std::abs(mid.position.x - 5.0f) < 1e-4f);
    CHECK(std::abs(mid.distance - 12.0f) < 1e-4f);
    const CameraState snapped = interpolate_camera(prev, curr, true, 0.25f);
    CHECK(std::abs(snapped.position.x - 10.0f) < 1e-4f);

    // 2. Decoupled high-Hz FixedTimestepClock (120Hz presentation of 60Hz sim)
    FixedTimestepClock clock{1.0 / 60.0, 4u};
    const auto r1 = clock.advance(1.0 / 120.0);
    CHECK(r1.sim_ticks == 0u);
    CHECK(std::abs(r1.alpha - 0.5) < 1e-3);
    const auto r2 = clock.advance(1.0 / 120.0);
    CHECK(r2.sim_ticks == 1u);
    CHECK(r2.alpha < 1e-3);

    // 3. LateLatchInput (bypassed in deterministic mode, latches freshest in fluid mode)
    LateLatchInput latch;
    latch.publish(HostInputRight, HostInputConfirm);
    const InputSnapshot det = latch.latch(false, InputSnapshot{HostInputLeft, 0u});
    CHECK(det.held_mask == HostInputLeft);
    CHECK(det.pressed_mask == 0u);
    const InputSnapshot fluid = latch.latch(true, InputSnapshot{HostInputLeft, 0u});
    CHECK(fluid.held_mask == HostInputRight);
    CHECK(fluid.pressed_mask == HostInputConfirm);

    // 4. ArenaUIDrawList backed by FrameArena
    core::FrameArena arena{usize{1024} * 1024, usize{64} * 1024};
    ArenaUIDrawList ui{arena.current(), 512u};
    for (u32 i = 0; i < 64u; ++i) {
        CHECK(ui.push_quad(UIDrawQuad{{static_cast<f32>(i), 0.0f, 10.0f, 10.0f}, {1, 1, 1, 1}, 1u, 0u}));
    }
    CHECK(ui.count() == 64u);

    // 5. RHI coalesced upload batching + content-hash deduplication
    rhi::Device dev;
    const auto tex = dev.create_texture({16u, 16u, 1u, rhi::TextureFormat::RGBA8Unorm, "dedup", false, true});
    const auto vb = dev.create_buffer({256u, 16u, "vb", rhi::BufferUsage::Vertex});
    std::vector<byte> pixels(16u * 16u * 4u, byte{0xAB});
    std::vector<byte> verts(256u, byte{0x12});

    dev.reset_upload_stats();
    dev.begin_upload_batch();
    CHECK(dev.upload_texture_rgba8(tex, pixels));
    CHECK(dev.upload_buffer(vb, verts));
    CHECK(dev.end_upload_batch());
    const auto st1 = dev.upload_stats();
    CHECK(st1.staging_submits == 1u);
    CHECK(st1.texture_uploads == 1u);
    CHECK(st1.buffer_uploads == 1u);

    // Identical re-uploads are deduplicated (0 staging submits)
    dev.begin_upload_batch();
    CHECK(dev.upload_texture_rgba8(tex, pixels));
    CHECK(dev.upload_buffer(vb, verts));
    CHECK(dev.end_upload_batch());
    const auto st2 = dev.upload_stats();
    CHECK(st2.staging_submits == 1u);
    CHECK(st2.uploads_skipped_dedup == 2u);

    dev.destroy_buffer(vb);
    dev.destroy_texture(tex);
}

TEST_CASE("interpolation_test: vsync_jitter_snap_60Hz") {
    FixedTimestepClock clock{1.0 / 60.0, 4u};
    constexpr std::array<f64, 12> kJitterSec = {
        0.00020, -0.00020, 0.00018, -0.00019, 0.00024, -0.00024,
        0.00010, -0.00015, 0.00021, -0.00012, 0.00005, -0.00022,
    };

    for (const f64 jitter : kJitterSec) {
        const auto res = clock.advance((1.0 / 60.0) + jitter);
        CHECK(res.sim_ticks == 1u);
        CHECK(std::isfinite(res.alpha));
        CHECK(res.alpha == doctest::Approx(0.0).epsilon(1e-9));
        CHECK(clock.alpha() == doctest::Approx(0.0).epsilon(1e-9));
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
            const auto res = clock.advance(present_dt);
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
            const auto pose = interpolate_transform(prev, curr, false, static_cast<f32>(res.alpha));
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
    CHECK(clock180.advance(1.0 / 180.0).sim_ticks == 0u);
    CHECK(clock180.advance(1.0 / 180.0).sim_ticks == 0u);
    const auto tick3 = clock180.advance(1.0 / 180.0);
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
        const auto pose = interpolate_transform(prev, curr, false, bad);
        CHECK(std::isfinite(pose.position.x));
        CHECK(std::isfinite(pose.rotation.w));
        CHECK(std::isfinite(pose.scale.x));
        CHECK(pose.position.x == doctest::Approx(prev.position.x));

        const auto snapped_pose = interpolate_transform(prev, curr, true, bad);
        CHECK(snapped_pose.position.x == doctest::Approx(curr.position.x));

        const auto cam = interpolate_camera(cam_prev, cam_curr, false, bad);
        CHECK(std::isfinite(cam.position.x));
        CHECK(std::isfinite(cam.yaw_rad));
        CHECK(std::isfinite(cam.pan_offset.x));
        CHECK(cam.position.x == doctest::Approx(cam_prev.position.x));
        CHECK(cam.pan_offset.x == doctest::Approx(cam_prev.pan_offset.x));

        const auto snapped_cam = interpolate_camera(cam_prev, cam_curr, true, bad);
        CHECK(snapped_cam.position.x == doctest::Approx(cam_curr.position.x));
        CHECK(snapped_cam.pan_offset.x == doctest::Approx(cam_curr.pan_offset.x));
    }

    // Antipodal quaternions q and -q represent the same orientation: mid-slerp must not flip 360 degrees.
    const Quat q = math::normalize(Quat{0.8f, 0.2f, 0.4f, -0.1f});
    const sim::PrevTransform p_anti{Vec3{0.0f}, q, Vec3{1.0f}};
    const sim::Transform c_anti{Vec3{0.0f}, -q, Vec3{1.0f}};
    const auto mid_anti = interpolate_transform(p_anti, c_anti, false, 0.5f);
    CHECK(std::isfinite(mid_anti.rotation.w));
    CHECK(std::abs(math::dot(q, mid_anti.rotation)) > 0.9999f);
}

TEST_CASE("interpolation_test: camera_multiturn_yaw_and_pan_offset") {
    constexpr f32 kPi = std::numbers::pi_v<f32>;
    constexpr f32 kDegToRad = kPi / 180.0f;

    // 350 deg -> 10 deg takes +20 deg shortest arc across 0/360 seam.
    const CameraState prev_deg{Vec3{0.0f}, 350.0f * kDegToRad, 0.1f, 8.0f, Vec3{0.0f, 1.0f, 2.0f}};
    const CameraState curr_deg{Vec3{4.0f}, 10.0f * kDegToRad, 0.5f, 12.0f, Vec3{2.0f, 5.0f, -2.0f}};
    const CameraState mid_deg = interpolate_camera(prev_deg, curr_deg, false, 0.5f);
    CHECK(std::remainder(mid_deg.yaw_rad, 2.0f * kPi) == doctest::Approx(0.0f).epsilon(1e-4f));
    CHECK(mid_deg.pan_offset.x == doctest::Approx(1.0f));
    CHECK(mid_deg.pan_offset.y == doctest::Approx(3.0f));
    CHECK(mid_deg.pan_offset.z == doctest::Approx(0.0f));

    // Multi-turn wraparound: 3*pi + 0.1 -> -pi - 0.1 has shortest delta -0.2 rad.
    const CameraState prev_mt{Vec3{0.0f}, 3.0f * kPi + 0.1f, 0.0f, 5.0f, Vec3{-1.0f, 0.0f, 0.0f}};
    const CameraState curr_mt{Vec3{0.0f}, -kPi - 0.1f, 0.0f, 5.0f, Vec3{3.0f, 0.0f, 0.0f}};
    const CameraState mid_mt = interpolate_camera(prev_mt, curr_mt, false, 0.5f);
    CHECK(mid_mt.yaw_rad == doctest::Approx(3.0f * kPi).epsilon(1e-4f));
    CHECK(mid_mt.pan_offset.x == doctest::Approx(1.0f));

    // Teleport snaps pan_offset and yaw immediately.
    const CameraState snap = interpolate_camera(prev_mt, curr_mt, true, 0.25f);
    CHECK(snap.yaw_rad == doctest::Approx(curr_mt.yaw_rad));
    CHECK(snap.pan_offset.x == doctest::Approx(curr_mt.pan_offset.x));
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
        const auto proj = compute_viewport_projection(w, h, kBaseVfov);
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
        CHECK(!is_sphere_visible(no_guard, edge_pos, 0.01f));
        CHECK(is_sphere_visible(proj, edge_pos, 0.01f));

        // Far off-screen sphere, sphere behind camera, and sphere beyond far plane are culled.
        CHECK(!is_sphere_visible(proj, Vec3{bare_half_width * 2.0f, 0.0f, -kDepth}, 0.2f));
        CHECK(!is_sphere_visible(proj, Vec3{0.0f, 0.0f, 5.0f}, 0.5f));
        CHECK(!is_sphere_visible(proj, Vec3{0.0f, 0.0f, -2000.0f}, 1.0f));

        prev_hfov = proj.horizontal_fov_rad;
        prev_world_margin_x = world_margin_x;
    }

    // Zero viewport dimensions fall back safely to kBaseAspectRatio without NaN or division by zero.
    const auto p_zero = compute_viewport_projection(0u, 0u, kBaseVfov);
    CHECK(std::isfinite(p_zero.aspect_ratio));
    CHECK(p_zero.aspect_ratio == doctest::Approx(kBaseAspectRatio));
    CHECK(std::isfinite(p_zero.horizontal_fov_rad));
}
