#include <engine/client/interpolation.hpp>
#include <engine/client/ui.hpp>
#include <engine/core/arena.hpp>
#include <engine/core/clock.hpp>
#include <engine/rhi/rhi.hpp>
#include <engine/sim/world.hpp>

#include <chrono>
#include <cmath>
#include <doctest/doctest.h>
#include <iostream>
#include <stdexcept>
#include <vector>

namespace {

using namespace engine::client;
using namespace engine::core;
using namespace engine::sim;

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
    using namespace engine::client;
    using namespace engine::sim;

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

    // 4. ArenaUiDrawList backed by FrameArena
    engine::core::FrameArena arena{usize{1024} * 1024, usize{64} * 1024};
    ArenaUiDrawList ui{arena.current(), 512u};
    for (u32 i = 0; i < 64u; ++i) {
        CHECK(ui.push_quad(UiDrawQuad{{static_cast<f32>(i), 0.0f, 10.0f, 10.0f}, {1, 1, 1, 1}, 1u, 0u}));
    }
    CHECK(ui.count() == 64u);

    // 5. RHI coalesced upload batching + content-hash deduplication
    engine::rhi::Device dev;
    const auto tex = dev.create_texture({16u, 16u, 1u, engine::rhi::TextureFormat::RGBA8Unorm, "dedup", false, true});
    const auto vb = dev.create_buffer({256u, 16u, "vb", engine::rhi::BufferUsage::Vertex});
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
