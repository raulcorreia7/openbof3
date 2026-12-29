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

namespace {

using namespace client;
using namespace core;
using namespace rhi;
using namespace sim;
using namespace core::literals;

TEST_CASE("zero_frame_alloc_test: steady_state_frame_and_hd2d_pass_plan") {
    SimRuntime runtime;
    std::vector<PoseTrack> tracks;
    tracks.reserve(256u);
    for (u32 i = 0; i < 256u; ++i) {
        const Vec3 pos{static_cast<f32>(i), 0.0f, 0.0f};
        tracks.push_back(PoseTrack{.id = static_cast<u64>(i) + 1u, .prev = {pos}, .curr = {pos}});
    }
    runtime.Scheduler().RegisterSystem(SimPhase::Sim, "move_tracks"_id, [&tracks](f64 dt) {
        for (PoseTrack& t : tracks) t.curr.position.x += static_cast<f32>(dt);
    });

    FrameArena frame_arena{usize{4} * 1024 * 1024, usize{64} * 1024};
    Device device;
    const PipelineHandle pso = device.CreatePipeline({"steady"_id, 0xABCDu, "steady"});
    FrameGraph fg;
    Hd2dSceneSubmission scene{};
    scene.terrain_meshes.push_back({Mat4{1.0f}, 600u, pso});
    scene.billboard_sprites.push_back({Vec3{1.0f, 0.0f, 2.0f}, Vec2{1.0f, 1.0f}, 2.0f, 0u});
    scene.sprite_pipeline = scene.agx_pipeline = pso;

    auto step_frame = [&](int f, bool& ok) -> FrameStats {
        frame_arena.swap(false);
        auto* scratch = frame_arena.Current().Alloc<Vec4>(128);
        ok = ok && (scratch != nullptr);
        if (scratch) scratch[0] = Vec4{static_cast<f32>(f), 1.0f, 2.0f, 3.0f};
        CapturePrevPoses(tracks);
        runtime.Tick(1.0 / 60.0);
        ok = ok && (PresentInterpolated(tracks, 0.5, frame_arena.Current(), false).size() == 256u);
        fg.BindFrameArena(frame_arena);
        fg.Reset();
        BuildHd2dPipeline(fg, scene);
        (void)fg.Compile();
        return fg.Execute(device);
    };

    bool ok = true;
    CapturePrevPoses(tracks);
    for (int w = 0; w < 4; ++w) REQUIRE((step_frame(w, ok).pass_count == 3u && ok));

    fixtures::AllocationCounter steady_counter;
    u64 acc_hash = 0;
    for (int frame = 0; frame < 120; ++frame) acc_hash ^= step_frame(frame, ok).frame_hash;
    const u64 steady_allocs = steady_counter.Finish();
    (void)acc_hash;
    REQUIRE(ok);
    REQUIRE_MESSAGE(steady_allocs == 0u, "steady-state frame performed unexpected heap allocations!");
    device.DestroyPipeline(pso);

    const Hd2dPostConfig post_cfg = MakeHd2dPostPreset(Hd2dPresetId::Hd2dBalanced);
    fixtures::AllocationCounter plan_counter;
    usize pass_total = 0u;
    for (u64 f = 1u; f <= 120u; ++f) pass_total += PlanHd2dPasses(post_cfg, 1920u, 1080u).passes.size();
    const u64 plan_allocs = plan_counter.Finish();
    CHECK(pass_total == 120u * 6u);
    REQUIRE_MESSAGE(plan_allocs == 0u, "steady-state HD-2D pass planner allocated on heap!");
}

TEST_CASE("zero_frame_alloc_test: diorama gating and accessibility flags resolve cleanly") {
    CHECK(Hd2dPresetName(Hd2dPresetId::Diorama) == "diorama");
    const Hd2dPostConfig diorama = MakeHd2dPostPreset(Hd2dPresetId::Diorama);
    CHECK(diorama.diorama_details);

    rhi::DeviceCapabilities ultra{};
    ultra.max_fragment_samplers = 16u;
    ultra.supports_hdr_float = ultra.supports_compute = ultra.supports_depth_mrt = ultra.supports_msaa_4x = true;
    CHECK(ResolveEffectivePostConfig(diorama, ultra).diorama_details);

    auto basic = ultra;
    basic.is_software_rasterizer = true;
    CHECK_FALSE(ResolveEffectivePostConfig(diorama, basic).diorama_details);
    auto no_depth = ultra;
    no_depth.supports_depth_mrt = false;
    CHECK_FALSE(ResolveEffectivePostConfig(diorama, no_depth).diorama_details);

    Hd2dPostConfig acc = MakeHd2dPostPreset(Hd2dPresetId::Hd2dCinematic);
    acc.tonemap.exposure_ev = 2.0f;
    acc.reduced_motion = acc.flash_reduction = true;
    const Hd2dPostConfig eff = ResolveEffectivePostConfig(acc, ultra);
    CHECK((!eff.dof.enabled && eff.depth_of_field_tier == EffectIntensity::Off &&
           eff.bloom.intensity <= kDefaultBloomIntensity && eff.tonemap.exposure_ev <= 0.0f));
}

} // namespace
