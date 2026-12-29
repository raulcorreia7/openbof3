#include <engine/client/audio/audio.hpp>
#include <engine/client/render/frame_graph.hpp>
#include <engine/client/render/hd2d_post.hpp>
#include <engine/client/render/interpolation.hpp>
#include <engine/core/memory/arena.hpp>
#include <engine/core/memory/slot_map.hpp>
#include <engine/rhi/rhi.hpp>
#include <engine/sim/runtime.hpp>

#include <doctest/doctest.h>
#include <fixtures/allocation_counter.hpp>
#include <iostream>

namespace {

using namespace client;
using namespace core;
using namespace rhi;
using namespace sim;
using namespace core::literals;

TEST_CASE("zero_frame_alloc_test: run_zero_frame_allocations_test") {
    SimRuntime runtime;
    std::vector<PoseTrack> tracks;
    tracks.reserve(256u);
    for (u32 i = 0; i < 256u; ++i) {
        const Vec3 pos{static_cast<f32>(i), 0.0f, 0.0f};
        tracks.push_back(PoseTrack{.id = static_cast<u64>(i) + 1u, .prev = {pos}, .curr = {pos}});
    }

    runtime.Scheduler().RegisterSystem(SimPhase::Sim, "move_tracks"_id, [&tracks](f64 dt) {
        const f32 step = static_cast<f32>(dt);
        for (PoseTrack& track : tracks) {
            track.curr.position.x += step;
        }
    });

    FrameArena frame_arena{usize{4} * 1024 * 1024, usize{64} * 1024};
    Device device;
    const PipelineHandle pso = device.CreatePipeline(PipelineDesc{"steady"_id, 0xABCDu, "steady"});

    FrameGraph fg;
    Hd2dSceneSubmission scene{};
    scene.terrain_meshes.push_back(MeshInstance{Mat4{1.0f}, 600u, pso});
    scene.billboard_sprites.push_back(SpriteInstance{Vec3{1.0f, 0.0f, 2.0f}, Vec2{1.0f, 1.0f}, 2.0f, 0u});
    scene.sprite_pipeline = pso;
    scene.agx_pipeline = pso;

    CapturePrevPoses(tracks);
    for (int w = 0; w < 4; ++w) {
        frame_arena.swap(false);
        auto* scratch = frame_arena.Current().Alloc<Vec4>(128);
        REQUIRE_MESSAGE(scratch != nullptr, "warmup FrameArena alloc failed");
        CapturePrevPoses(tracks);
        runtime.Tick(1.0 / 60.0);
        const auto presented = PresentInterpolated(tracks, 0.5, frame_arena.Current(), false);
        REQUIRE_MESSAGE(presented.size() == 256u, "warmup PresentInterpolated count mismatch");
        fg.BindFrameArena(frame_arena);
        fg.Reset();
        BuildHd2dPipeline(fg, scene);
        (void)fg.Compile();
        const FrameStats st = fg.Execute(device);
        REQUIRE_MESSAGE(st.pass_count == 3u, "warmup FrameGraph pass count mismatch");
    }

    fixtures::AllocationCounter steady_counter;

    u64 acc_hash = 0;
    for (int frame = 0; frame < 120; ++frame) {
        frame_arena.swap(false);
        auto* per_frame = frame_arena.Current().Alloc<Vec4>(128);
        per_frame[0] = Vec4{static_cast<f32>(frame), 1.0f, 2.0f, 3.0f};
        CapturePrevPoses(tracks);
        runtime.Tick(1.0 / 60.0);
        const auto presented = PresentInterpolated(tracks, 0.5, frame_arena.Current(), false);
        REQUIRE_MESSAGE(presented.size() == 256u, "steady PresentInterpolated count mismatch");
        fg.BindFrameArena(frame_arena);
        fg.Reset();
        BuildHd2dPipeline(fg, scene);
        (void)fg.Compile();
        const FrameStats st = fg.Execute(device);
        acc_hash ^= st.frame_hash;
    }

    const u64 steady_allocs = steady_counter.Finish();

    std::cout << "ZeroFrameAllocations: 120 steady-state frames, heap_allocs=" << steady_allocs << ", hash=" << acc_hash
              << "\n";
    REQUIRE_MESSAGE(steady_allocs == 0u, "steady-state frame performed unexpected heap allocations!");

    device.DestroyPipeline(pso);
}

TEST_CASE("zero_frame_alloc_test: hd2d pass planning incurs zero allocs") {
    const Hd2dPostConfig post_cfg = MakeHd2dPostPreset(Hd2dPresetId::Hd2dBalanced);
    fixtures::AllocationCounter counter;
    usize pass_total = 0u;
    for (u64 frame = 1u; frame <= 120u; ++frame) {
        const Hd2dPassPlan plan = PlanHd2dPasses(post_cfg, 1920u, 1080u);
        pass_total += plan.passes.size();
    }
    const u64 steady_allocs = counter.Finish();
    CHECK(pass_total == 120u * 6u);
    REQUIRE_MESSAGE(steady_allocs == 0u, "steady-state HD-2D pass planner allocated on heap!");
}

TEST_CASE("zero_frame_alloc_test: diorama gating and accessibility flags resolve cleanly") {
    CHECK(Hd2dPresetName(Hd2dPresetId::Diorama) == "diorama");
    Hd2dPostConfig diorama = MakeHd2dPostPreset(Hd2dPresetId::Diorama);
    CHECK(diorama.diorama_details);

    rhi::DeviceCapabilities ultra{};
    ultra.max_fragment_samplers = 16u;
    ultra.supports_hdr_float = true;
    ultra.supports_compute = true;
    ultra.supports_depth_mrt = true;
    ultra.supports_msaa_4x = true;

    const Hd2dPostConfig ultra_eff = ResolveEffectivePostConfig(diorama, ultra);
    CHECK(ultra_eff.diorama_details);

    // Basic tier or missing depth MRT disables diorama_details.
    rhi::DeviceCapabilities basic = ultra;
    basic.is_software_rasterizer = true;
    CHECK_FALSE(ResolveEffectivePostConfig(diorama, basic).diorama_details);

    rhi::DeviceCapabilities no_depth = ultra;
    no_depth.supports_depth_mrt = false;
    CHECK_FALSE(ResolveEffectivePostConfig(diorama, no_depth).diorama_details);

    // Accessibility flags suppress DoF motion and clamp bloom/exposure.
    Hd2dPostConfig acc = MakeHd2dPostPreset(Hd2dPresetId::Hd2dCinematic);
    acc.tonemap.exposure_ev = 2.0f;
    acc.reduced_motion = true;
    acc.flash_reduction = true;
    const Hd2dPostConfig acc_eff = ResolveEffectivePostConfig(acc, ultra);
    CHECK_FALSE(acc_eff.dof.enabled);
    CHECK(acc_eff.depth_of_field_tier == EffectIntensity::Off);
    CHECK(acc_eff.bloom.intensity <= kDefaultBloomIntensity);
    CHECK(acc_eff.tonemap.exposure_ev <= 0.0f);
}

} // namespace
