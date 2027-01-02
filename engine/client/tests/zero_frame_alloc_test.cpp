#include <engine/client/audio/audio.hpp>
#include <engine/client/render/frame_graph.hpp>
#include <engine/client/render/hd2d_post.hpp>
#include <engine/client/render/interpolation.hpp>
#include <engine/core/memory/arena.hpp>
#include <engine/core/memory/slot_map.hpp>
#include <engine/rhi/rhi.hpp>
#include <engine/sim/runtime.hpp>

#include "../render/renderer_internal.hpp"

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

TEST_CASE("zero_frame_alloc_test: changing draw IDs and attached sprite layers reuse projection storage") {
    using namespace client::internal;
    modding::SpriteExtensionPack pack{.pack_name = "layers", .areas = {1u}, .tiles = {}};
    for (const auto* id : {"cape", "trim"}) {
        auto& tile = pack.tiles.emplace_back();
        tile.id = id;
        tile.parent_joint.size = 16u;
        tile.w = tile.h = 16u;
        tile.material.normal_map = "materials/wardrobe/fabric_normal.png";
    }
    modding::SpriteExtensionRegistry registry;
    registry.RegisterPack(std::move(pack));
    const SpriteCompositionContext context{.registry = &registry, .area_id = 1u};
    RenderFrameOutput frame;
    frame.camera.active = true;
    constexpr u64 kSpriteCount = 256u;
    for (u64 id = 1u; id <= kSpriteCount; ++id) {
        frame.world_sprites.push_back({.texture_id = id, .joint_size = 16u});
        auto& meta = frame.draw_meta.emplace_back();
        meta.struct_size = sizeof(meta);
        meta.draw_id = id;
        meta.render_class = static_cast<u8>(contract::RenderClass::Actor);
    }

    Scene world;
    const auto camera = BuildWorldCameraBasis(frame.camera, {320u, 240u});
    ankerl::unordered_dense::map<u64, WorldTextureSlot> textures;
    for (auto& sprite : frame.world_sprites) {
        sprite.world_space = true;
        sprite.size = {1.0f, 2.0f};
        sprite.pivot = {0.25f, 1.0f};
        auto& tex = textures[sprite.texture_id].texture;
        tex.handle = TextureHandle{1u, 1u};
        tex.size = {16u, 16u};
    }
    world.project_sprite_shadows = true;
    frame.environment.hd_lighting = true;
    frame.environment.sun_direction = {0.4f, 0.8f, 0.45f};
    frame.environment.sun_color = {1.0f, 0.98f, 0.92f, 1.0f};
    const auto post = MakeHd2dPostPreset(Hd2dPresetId::Hd2dBalanced);
    VisualFxSystem fx;
    WeatherParticlePool pool;
    REQUIRE(fx.SubmitLocalLight({.position = {160.0f, 120.0f, 8.0f},
                                 .radius = 48.0f,
                                 .linear_color = {1.0f, 0.5f, 0.2f},
                                 .intensity = 1.0f,
                                 .active = true}));
    const auto submit = [&](u64 draw_id) {
        frame.draw_meta.front().draw_id = draw_id;
        if (!world.Geometry(frame, {})) return false;
        const auto lighting = BuildWorldLightingState(frame.environment, post, fx, pool, {320u, 240u}, 0.0f, &camera);
        const auto atlas = BuildShadowCascadeHostUniforms({}, lighting, 2048u, true);
        if (atlas.light_dir_and_count.w != 4.0f || lighting.local_light_count != 1u) return false;
        AppendWorldGeometryWithBasis(world, frame, camera, true, textures, &lighting, &context);
        if (world.sprite_shadows.size() != kSpriteCount || !world.sprite_shadows.back().owner) return false;
        return world.projected_sprite_meta.size() == 3u * kSpriteCount;
    };
    REQUIRE(submit(kSpriteCount + 1u));
    fixtures::AllocationCounter counter;
    bool complete = true;
    for (u64 i = 0u; i < 120u; ++i) complete &= submit(kSpriteCount + 2u + i);
    const u64 allocations = counter.Finish();
    REQUIRE(complete);
    CHECK(allocations == 0u);
    CHECK(world.sprite_shadows.back().support_x_depth.x == doctest::Approx(0.5f));
    const auto* cape = world.projected_sprite_meta[1].extension;
    const auto* trim = world.projected_sprite_meta[2].extension;
    REQUIRE((cape != nullptr && trim != nullptr));
    CHECK((cape->id == "cape" && trim->id == "trim"));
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
