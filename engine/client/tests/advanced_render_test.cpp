#include <engine/client/advanced_render.hpp>

#include <chrono>
#include <doctest/doctest.h>
#include <iostream>
#include <vector>

namespace {

using namespace engine::client;
using namespace engine::core::literals;

TEST_CASE("advanced_render: hd2d_sprite_material_shading") {
    Hd2dSpriteMaterial mat{};
    mat.normal_world = Vec3{0.0f, 0.2f, 0.98f};
    mat.roughness = 0.4f;
    mat.metallic = 0.1f;
    mat.emissive_color = Vec3{0.8f, 0.2f, 0.1f};
    mat.emissive_intensity = 0.5f;
    mat.palette_lut_bindless = 7u;
    mat.palette_row = 2u;
    mat.alpha_cutout = 0.5f;

    // Transparent pixel below cutout is discarded cleanly
    const Vec4 cut = shade_hd2d_sprite_pixel(mat, Vec4{1.0f, 1.0f, 1.0f, 0.2f}, Vec3{0.0f}, Vec3{0.0f, 0.0f, 1.0f},
                                             Vec3{0.0f, 1.0f, 1.0f}, Vec3{1.0f, 0.95f, 0.9f}, {}, Vec3{0.1f});
    CHECK(cut.w == doctest::Approx(0.0f));

    // Opaque pixel receives palette-LUT albedo + sunlight + local point light + emissive + GI
    const std::vector<PointLight> lights{
        PointLight{Vec3{1.0f, 0.0f, 2.0f}, 10.0f, Vec3{0.2f, 0.6f, 1.0f}, 2.0f, false},
    };
    const Vec4 lit =
        shade_hd2d_sprite_pixel(mat, Vec4{0.8f, 0.7f, 0.6f, 1.0f}, Vec3{0.0f}, Vec3{0.0f, 0.0f, 1.0f},
                                Vec3{0.0f, 0.6f, 0.8f}, Vec3{1.0f, 0.95f, 0.85f}, lights, Vec3{0.15f, 0.15f, 0.2f});
    CHECK(lit.w == doctest::Approx(1.0f));
    CHECK(lit.x > 0.8f); // includes emissive + sun + GI
    CHECK(lit.z > 0.5f); // includes blue point light
}

TEST_CASE("advanced_render: clustered_forward_plus_128_lights_and_radiance_cascades_under_8_3ms") {
    std::vector<PointLight> lights;
    lights.reserve(144u);
    for (u32 i = 0u; i < 144u; ++i) {
        const u32 col = i % 12u;
        const u32 row = i / 12u;
        const f32 fx = -28.0f + static_cast<f32>(col) * 5.0f;
        const f32 fz = -28.0f + static_cast<f32>(row) * 5.0f;
        lights.push_back(PointLight{Vec3{fx, 2.0f, fz}, 10.0f, Vec3{1.0f, 0.75f, 0.45f}, 1.5f, false});
    }
    const std::vector<Vec4> emissives{Vec4{0.0f, 1.0f, 0.0f, 2.0f}};

    ClusteredLightGrid grid;
    RadianceCascadesSolver gi;
    const ClusterGridConfig grid_cfg{};
    const RadianceCascadesConfig rc_cfg{};

    // Warmup once
    grid.cull_lights(grid_cfg, lights);
    gi.solve(rc_cfg, lights, emissives);

    const auto t0 = std::chrono::steady_clock::now();
    grid.cull_lights(grid_cfg, lights);
    const auto t1 = std::chrono::steady_clock::now();
    gi.solve(rc_cfg, lights, emissives);
    const auto t2 = std::chrono::steady_clock::now();
    const f64 cull_ms = std::chrono::duration<f64, std::milli>(t1 - t0).count();
    const f64 rc_ms = std::chrono::duration<f64, std::milli>(t2 - t1).count();
    const f64 total_ms = cull_ms + rc_ms;

    CHECK(grid.total_assignments > 144u);
    const u32 center_cluster = grid.cluster_index_for_pos(Vec3{0.0f, 2.0f, 0.0f});
    CHECK(!grid.lights_for_cluster(center_cluster).empty());

    const Vec3 irr = gi.sample_irradiance(Vec3{0.0f, 2.0f, 0.0f});
    CHECK(irr.x > 0.1f);
    CHECK(irr.y > 0.08f);
    CHECK(irr.z > 0.05f);
    CHECK(total_ms <= 8.3);

    std::cout << "[engine_client_advanced_render] lights=" << lights.size()
              << " cluster_assignments=" << grid.total_assignments << " cull_ms=" << cull_ms
              << " radiance_cascades_ms=" << rc_ms << " total_ms=" << total_ms << '\n';
}

TEST_CASE("advanced_render: hardware_rtx_ray_queries_live_toggle_no_restart") {
    engine::rhi::Device device;
    device.set_ray_query_support(true);
    REQUIRE(device.supports_ray_queries());

    const std::vector<SceneOccluder> occluders{
        SceneOccluder{Vec3{2.0f, 0.0f, -1.0f}, Vec3{4.0f, 4.0f, 1.0f}, Vec3{0.9f, 0.3f, 0.2f}, 0.5f},
    };
    // Shadow ray toward +X hits the occluder; unoccluded lighting differs from RT-shadowed lighting
    const Vec3 base_gi{0.1f, 0.1f, 0.12f};
    const Vec3 no_rt = evaluate_rtx_lighting(Vec3{0.0f, 1.0f, 0.0f}, Vec3{0.0f, 1.0f, 0.0f}, Vec3{-1.0f, 0.5f, 0.0f},
                                             Vec3{1.0f, 0.0f, 0.0f}, Vec3{2.0f, 2.0f, 2.0f},
                                             RtxConfig{false, false, false}, occluders, base_gi);
    const Vec3 with_rt = evaluate_rtx_lighting(Vec3{0.0f, 1.0f, 0.0f}, Vec3{0.0f, 1.0f, 0.0f}, Vec3{-1.0f, 0.5f, 0.0f},
                                               Vec3{1.0f, 0.0f, 0.0f}, Vec3{2.0f, 2.0f, 2.0f},
                                               RtxConfig{true, true, true}, occluders, base_gi);
    CHECK(with_rt.x != doctest::Approx(no_rt.x));

    // Live toggle on the SAME rhi::Device (zero restart!) updates FrameGraph pass structure & frame_hash
    AdvancedHd2dScene scene{};
    scene.light_count = 144u;
    scene.light_cull_pso = device.create_pipeline(engine::rhi::PipelineDesc{"cull"_id, 1u, "cull"});
    scene.radiance_cascades_pso = device.create_pipeline(engine::rhi::PipelineDesc{"rc"_id, 2u, "rc"});
    scene.rtx_rayquery_pso = device.create_pipeline(engine::rhi::PipelineDesc{"rtx"_id, 3u, "rtx"});
    scene.base_scene.agx_pipeline = device.create_pipeline(engine::rhi::PipelineDesc{"agx"_id, 4u, "agx"});

    ModPostPassRegistry mods;
    engine::slang::ShaderCache cache;

    FrameGraph fg_rc;
    scene.gi_tier = GiTier::RadianceCascades;
    REQUIRE(build_advanced_hd2d_pipeline(fg_rc, device, scene, mods, cache).has_value());
    (void)fg_rc.compile();
    const auto stats_rc = fg_rc.execute(device);

    const auto t_rtx0 = std::chrono::steady_clock::now();
    FrameGraph fg_rtx;
    scene.gi_tier = GiTier::HardwareRtx;
    REQUIRE(build_advanced_hd2d_pipeline(fg_rtx, device, scene, mods, cache).has_value());
    (void)fg_rtx.compile();
    const auto stats_rtx = fg_rtx.execute(device);
    const auto t_rtx1 = std::chrono::steady_clock::now();
    const f64 rtx_toggle_ms = std::chrono::duration<f64, std::milli>(t_rtx1 - t_rtx0).count();

    CHECK(stats_rc.dispatch_calls == 2u);
    CHECK(stats_rtx.dispatch_calls == 2u);
    CHECK(stats_rc.frame_hash != stats_rtx.frame_hash);
    std::cout << "[engine_client_advanced_render] rtx_live_toggle_ms=" << rtx_toggle_ms << '\n';
}

TEST_CASE("advanced_render: mod_injectable_slang_post_passes_and_hot_reload_under_100ms") {
    engine::rhi::Device device;
    AdvancedHd2dScene scene{};
    scene.light_count = 128u;
    scene.light_cull_pso = device.create_pipeline(engine::rhi::PipelineDesc{"cull"_id, 11u, "cull"});
    scene.radiance_cascades_pso = device.create_pipeline(engine::rhi::PipelineDesc{"rc"_id, 12u, "rc"});
    scene.base_scene.agx_pipeline = device.create_pipeline(engine::rhi::PipelineDesc{"agx"_id, 13u, "agx"});

    ModPostPassRegistry mods;
    mods.register_pass(ModPostPassDesc{"mod.crt"_id, 20, "mods/crt.slang", "float4 ps_main() { return 1; }", true, {}});
    mods.register_pass(
        ModPostPassDesc{"mod.bloom"_id, 10, "mods/bloom.slang", "float4 ps_main() { return 2; }", true, {}});

    const auto ordered = mods.ordered_enabled_passes();
    REQUIRE(ordered.size() == 2u);
    CHECK(ordered[0]->id == "mod.bloom"_id);
    CHECK(ordered[1]->id == "mod.crt"_id);

    engine::slang::ShaderCache cache;
    FrameGraph fg1;
    const auto injected1 = build_advanced_hd2d_pipeline(fg1, device, scene, mods, cache);
    REQUIRE(injected1.has_value());
    CHECK(*injected1 == 2u);
    (void)fg1.compile();
    const auto stats1 = fg1.execute(device);
    CHECK(stats1.pass_count == 3u); // Hd2dForwardPlusAgx + 2 mod post passes

    // Hot-reload modified Slang post pass and verify < 100 ms + updated frame_hash!
    const auto t0 = std::chrono::steady_clock::now();
    cache.invalidate_path("mods/crt.slang");
    mods.register_pass(
        ModPostPassDesc{"mod.crt"_id, 20, "mods/crt.slang", "float4 ps_main() { return 0.5; }", true, {}});
    FrameGraph fg2;
    const auto injected2 = build_advanced_hd2d_pipeline(fg2, device, scene, mods, cache);
    REQUIRE(injected2.has_value());
    (void)fg2.compile();
    const auto stats2 = fg2.execute(device);
    const auto t1 = std::chrono::steady_clock::now();
    const f64 reload_ms = std::chrono::duration<f64, std::milli>(t1 - t0).count();

    CHECK(stats1.frame_hash != stats2.frame_hash);
    CHECK(reload_ms < 100.0);

    std::cout << "[engine_client_advanced_render] slang_post_pass_hot_reload_ms=" << reload_ms << '\n';
}

TEST_CASE("advanced_render: shader_cache_rejects_unimplemented_spirv_and_dxil_honestly") {
    engine::slang::ShaderCache cache;
    const engine::slang::ShaderCompileRequest spirv_req{"test.spirv"_id, "mods/test.slang",
                                                        "float4 ps_main() { return 1; }", "ps_main",
                                                        engine::slang::ShaderTarget::SpirV};
    const auto spirv_res = cache.compile_or_load(spirv_req);
    CHECK(!spirv_res.has_value());

    const engine::slang::ShaderCompileRequest dxil_req{"test.dxil"_id, "mods/test.slang",
                                                       "float4 ps_main() { return 1; }", "ps_main",
                                                       engine::slang::ShaderTarget::Dxil};
    const auto dxil_res = cache.compile_or_load(dxil_req);
    CHECK(!dxil_res.has_value());
}

} // namespace
