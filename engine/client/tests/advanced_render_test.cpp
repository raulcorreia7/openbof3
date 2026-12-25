#include <engine/client/advanced_render.hpp>
#include <engine/core/dynlib.hpp>

#include <array>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <doctest/doctest.h>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <vector>

namespace {

using namespace client;
using namespace core::literals;

constexpr f64 kReleaseRenderBudgetMs = 8.3;
constexpr f64 kDebugRenderBudgetMs = 60.0;
constexpr f64 kSanitizerRenderBudgetMs = 150.0;
constexpr f64 kHotReloadBudgetMs = 100.0;
constexpr usize kSpirvMinHeaderBytes = 20u;
constexpr usize kSpirvWordBytes = 4u;
constexpr usize kSpirvVersionOffset = 4u;
constexpr usize kSpirvBoundOffset = 12u;
constexpr u32 kSpirvMagic = 0x07230203u;
constexpr u32 kSpirvMinVersion = 0x00010000u;

constexpr f32 kTestNormalY = 0.2f;
constexpr f32 kTestNormalZ = 0.98f;
constexpr f32 kTestRoughness = 0.4f;
constexpr f32 kTestMetallic = 0.1f;
constexpr f32 kTestEmissiveR = 0.8f;
constexpr u32 kTestPaletteBindless = 7u;
constexpr f32 kMinLitRed = 0.8f;
constexpr u32 kTestClusterCount = 8u;
constexpr u32 kTestLightGridSide = 12u;
constexpr u32 kTestLightCount = kTestLightGridSide * kTestLightGridSide;
constexpr u32 kModLightCount = 128u;
constexpr f32 kTestLightRadius = 10.0f;
constexpr f32 kTestLightGreen = 0.75f;
constexpr f32 kTestLightBlue = 0.45f;
constexpr f32 kTestLightIntensity = 1.5f;
constexpr f32 kMinIrrRed = 0.1f;
constexpr f32 kMinIrrGreen = 0.08f;
constexpr f32 kMinIrrBlue = 0.05f;
constexpr u64 kCullPsoKey = 1u;
constexpr u64 kRcPsoKey = 2u;
constexpr u64 kRtxPsoKey = 3u;
constexpr u64 kAgxPsoKey = 4u;
constexpr u64 kModCullPsoKey = 11u;
constexpr u64 kModRcPsoKey = 12u;
constexpr u64 kModAgxPsoKey = 13u;
constexpr i32 kBloomPriority = 10;
constexpr i32 kCrtPriority = 20;

[[nodiscard]] constexpr f64 RenderBudgetMs() noexcept {
#if defined(__SANITIZE_ADDRESS__)
    return kSanitizerRenderBudgetMs;
#elif defined(__has_feature)
  #if __has_feature(address_sanitizer)
    return kSanitizerRenderBudgetMs;
  #elif !defined(NDEBUG)
    return kDebugRenderBudgetMs;
  #else
    return kReleaseRenderBudgetMs;
  #endif
#elif !defined(NDEBUG)
    return kDebugRenderBudgetMs;
#else
    return kReleaseRenderBudgetMs;
#endif
}

void VerifySpirvHeader(const std::vector<byte>& blob) {
    CHECK(blob.size() >= kSpirvMinHeaderBytes);
    CHECK((blob.size() % kSpirvWordBytes) == 0u);
    u32 magic = 0;
    u32 version = 0;
    u32 bound = 0;
    std::memcpy(&magic, blob.data(), sizeof(u32));
    std::memcpy(&version, blob.data() + kSpirvVersionOffset, sizeof(u32));
    std::memcpy(&bound, blob.data() + kSpirvBoundOffset, sizeof(u32));
    CHECK(magic == kSpirvMagic);
    CHECK(version >= kSpirvMinVersion);
    CHECK(bound > 0u);
}

void ValidateSpirvWithTool(const std::filesystem::path& cache_dir, const std::vector<byte>& vs_blob,
                           const std::vector<byte>& fs_blob) {
    std::error_code ec;
    if (!std::filesystem::exists("/usr/bin/spirv-val", ec)) return;
    const auto vs_spv = cache_dir / "tri.vert.spv";
    const auto fs_spv = cache_dir / "tri.frag.spv";
    const auto write_spv = [](const std::filesystem::path& path, const std::vector<byte>& data) {
        std::ofstream ofs(path, std::ios::binary | std::ios::trunc);
        ofs.write(reinterpret_cast<const char*>(data.data()), static_cast<std::streamsize>(data.size()));
    };
    write_spv(vs_spv, vs_blob);
    write_spv(fs_spv, fs_blob);
    const Str cmd_vs = Str("/usr/bin/spirv-val --target-env vulkan1.2 \"") + vs_spv.string() + "\"";
    const Str cmd_fs = Str("/usr/bin/spirv-val --target-env vulkan1.2 \"") + fs_spv.string() + "\"";
    CHECK(std::system(cmd_vs.c_str()) == 0);
    CHECK(std::system(cmd_fs.c_str()) == 0);
}

TEST_CASE("advanced_render: hd2d_sprite_material_shading") {
    Hd2dSpriteMaterial mat{};
    mat.normal_world = Vec3{0.0f, kTestNormalY, kTestNormalZ};
    mat.roughness = kTestRoughness;
    mat.metallic = kTestMetallic;
    mat.emissive_color = Vec3{kTestEmissiveR, kTestNormalY, kTestMetallic};
    mat.emissive_intensity = 0.5f;
    mat.palette_lut_bindless = kTestPaletteBindless;
    mat.palette_row = 2u;
    mat.alpha_cutout = 0.5f;

    // Transparent pixel below cutout is discarded cleanly
    const Vec4 cut = ShadeHd2dSpritePixel(mat, Vec4{1.0f, 1.0f, 1.0f, 0.2f}, Vec3{0.0f}, Vec3{0.0f, 0.0f, 1.0f},
                                          Vec3{0.0f, 1.0f, 1.0f}, Vec3{1.0f, 0.95f, 0.9f}, {}, Vec3{0.1f});
    CHECK(cut.w == doctest::Approx(0.0f));

    // Opaque pixel receives palette-LUT albedo + sunlight + local point light + emissive + GI
    const std::vector<PointLight> lights{
        PointLight{Vec3{1.0f, 0.0f, 2.0f}, 10.0f, Vec3{0.2f, 0.6f, 1.0f}, 2.0f, false},
    };
    const Vec4 lit =
        ShadeHd2dSpritePixel(mat, Vec4{0.8f, 0.7f, 0.6f, 1.0f}, Vec3{0.0f}, Vec3{0.0f, 0.0f, 1.0f},
                             Vec3{0.0f, 0.6f, 0.8f}, Vec3{1.0f, 0.95f, 0.85f}, lights, Vec3{0.15f, 0.15f, 0.2f});
    CHECK(lit.w == doctest::Approx(1.0f));
    CHECK(lit.x > kMinLitRed); // includes emissive + sun + GI
    CHECK(lit.z > 0.5f);       // includes blue point light
}

TEST_CASE("advanced_render: clustered lights include tangent faces and exclude distant corners") {
    const ClusterGridConfig cfg{2, 2, 2, Vec3{0}, Vec3{2}};
    const std::array lights{PointLight{Vec3{.5f}, .5f}, PointLight{Vec3{1.5f}, .9f}};
    ClusteredLightGrid grid;
    grid.CullLights(cfg, lights);
    REQUIRE(grid.total_assignments == 12);
    for (u32 i = 0; i < kTestClusterCount; ++i) {
        const auto ids = grid.LightsForCluster(i);
        const bool touches = i == 0 || i == 1 || i == 2 || i == 4;
        REQUIRE(ids.size() == (touches ? 2 : 1));
        if (touches) CHECK(ids.front() == 0);
        CHECK(ids.back() == 1);
    }
}

TEST_CASE("advanced_render: clustered_forward_plus_128_lights_and_radiance_cascades_under_8_3ms") {
    std::vector<PointLight> lights;
    lights.reserve(kTestLightCount);
    for (u32 i = 0u; i < kTestLightCount; ++i) {
        const u32 col = i % kTestLightGridSide;
        const u32 row = i / kTestLightGridSide;
        const f32 fx = -28.0f + static_cast<f32>(col) * 5.0f;
        const f32 fz = -28.0f + static_cast<f32>(row) * 5.0f;
        lights.push_back(PointLight{Vec3{fx, 2.0f, fz}, kTestLightRadius, Vec3{1.0f, kTestLightGreen, kTestLightBlue},
                                    kTestLightIntensity, false});
    }
    const std::vector<Vec4> emissives{Vec4{0.0f, 1.0f, 0.0f, 2.0f}};

    ClusteredLightGrid grid;
    RadianceCascadesSolver gi;
    const ClusterGridConfig grid_cfg{};
    const RadianceCascadesConfig rc_cfg{};

    // Warmup once
    grid.CullLights(grid_cfg, lights);
    gi.Solve(rc_cfg, lights, emissives);

    const auto t0 = std::chrono::steady_clock::now();
    grid.CullLights(grid_cfg, lights);
    const auto t1 = std::chrono::steady_clock::now();
    gi.Solve(rc_cfg, lights, emissives);
    const auto t2 = std::chrono::steady_clock::now();
    const f64 cull_ms = std::chrono::duration<f64, std::milli>(t1 - t0).count();
    const f64 rc_ms = std::chrono::duration<f64, std::milli>(t2 - t1).count();
    const f64 total_ms = cull_ms + rc_ms;

    CHECK(grid.total_assignments > kTestLightCount);
    const u32 center_cluster = grid.ClusterIndexForPos(Vec3{0.0f, 2.0f, 0.0f});
    CHECK(!grid.LightsForCluster(center_cluster).empty());

    const Vec3 irr = gi.SampleIrradiance(Vec3{0.0f, 2.0f, 0.0f});
    CHECK(irr.x > kMinIrrRed);
    CHECK(irr.y > kMinIrrGreen);
    CHECK(irr.z > kMinIrrBlue);
    CHECK(total_ms <= RenderBudgetMs());

    std::cout << "[engine_client_advanced_render] lights=" << lights.size()
              << " cluster_assignments=" << grid.total_assignments << " cull_ms=" << cull_ms
              << " radiance_cascades_ms=" << rc_ms << " total_ms=" << total_ms << " budget_ms=" << RenderBudgetMs()
              << '\n';
}

TEST_CASE("advanced_render: hardware_rtx_ray_queries_live_toggle_no_restart") {
    rhi::Device device;
    device.SetRayQuerySupport(true);
    REQUIRE(device.SupportsRayQueries());

    const std::vector<SceneOccluder> occluders{
        SceneOccluder{Vec3{2.0f, 0.0f, -1.0f}, Vec3{4.0f, 4.0f, 1.0f}, Vec3{0.9f, 0.3f, 0.2f}, 0.5f},
    };
    // Shadow ray toward +X hits the occluder; unoccluded lighting differs from RT-shadowed lighting
    const Vec3 base_gi{0.1f, 0.1f, 0.12f};
    const Vec3 no_rt = EvaluateRtxLighting(Vec3{0.0f, 1.0f, 0.0f}, Vec3{0.0f, 1.0f, 0.0f}, Vec3{-1.0f, 0.5f, 0.0f},
                                           Vec3{1.0f, 0.0f, 0.0f}, Vec3{2.0f, 2.0f, 2.0f},
                                           RtxConfig{false, false, false}, occluders, base_gi);
    const Vec3 with_rt = EvaluateRtxLighting(Vec3{0.0f, 1.0f, 0.0f}, Vec3{0.0f, 1.0f, 0.0f}, Vec3{-1.0f, 0.5f, 0.0f},
                                             Vec3{1.0f, 0.0f, 0.0f}, Vec3{2.0f, 2.0f, 2.0f},
                                             RtxConfig{true, true, true}, occluders, base_gi);
    CHECK(with_rt.x != doctest::Approx(no_rt.x));

    // Live toggle on the SAME rhi::Device (zero restart!) updates FrameGraph pass structure & frame_hash
    AdvancedHd2dScene scene{};
    scene.light_count = kTestLightCount;
    scene.light_cull_pso = device.CreatePipeline(rhi::PipelineDesc{"cull"_id, kCullPsoKey, "cull"});
    scene.radiance_cascades_pso = device.CreatePipeline(rhi::PipelineDesc{"rc"_id, kRcPsoKey, "rc"});
    scene.rtx_rayquery_pso = device.CreatePipeline(rhi::PipelineDesc{"rtx"_id, kRtxPsoKey, "rtx"});
    scene.base_scene.agx_pipeline = device.CreatePipeline(rhi::PipelineDesc{"agx"_id, kAgxPsoKey, "agx"});

    ModPostPassRegistry mods;
    rhi::ShaderCache cache;

    FrameGraph fg_rc;
    scene.gi_tier = GiTier::RadianceCascades;
    REQUIRE(BuildAdvancedHd2dPipeline(fg_rc, device, scene, mods, cache).has_value());
    (void)fg_rc.Compile();
    const auto stats_rc = fg_rc.Execute(device);

    const auto t_rtx0 = std::chrono::steady_clock::now();
    FrameGraph fg_rtx;
    scene.gi_tier = GiTier::HardwareRtx;
    REQUIRE(BuildAdvancedHd2dPipeline(fg_rtx, device, scene, mods, cache).has_value());
    (void)fg_rtx.Compile();
    const auto stats_rtx = fg_rtx.Execute(device);
    const auto t_rtx1 = std::chrono::steady_clock::now();
    const f64 rtx_toggle_ms = std::chrono::duration<f64, std::milli>(t_rtx1 - t_rtx0).count();

    CHECK(stats_rc.dispatch_calls == 2u);
    CHECK(stats_rtx.dispatch_calls == 2u);
    CHECK(stats_rc.frame_hash != stats_rtx.frame_hash);
    std::cout << "[engine_client_advanced_render] rtx_live_toggle_ms=" << rtx_toggle_ms << '\n';
}

TEST_CASE("advanced_render: mod_injectable_slang_post_passes_and_hot_reload_under_100ms") {
    rhi::Device device;
    AdvancedHd2dScene scene{};
    scene.light_count = kModLightCount;
    scene.light_cull_pso = device.CreatePipeline(rhi::PipelineDesc{"cull"_id, kModCullPsoKey, "cull"});
    scene.radiance_cascades_pso = device.CreatePipeline(rhi::PipelineDesc{"rc"_id, kModRcPsoKey, "rc"});
    scene.base_scene.agx_pipeline = device.CreatePipeline(rhi::PipelineDesc{"agx"_id, kModAgxPsoKey, "agx"});

    ModPostPassRegistry mods;
    mods.RegisterPass(
        ModPostPassDesc{"mod.crt"_id, kCrtPriority, "mods/crt.slang", "float4 ps_main() { return 1; }", true, {}});
    mods.RegisterPass(ModPostPassDesc{
        "mod.bloom"_id, kBloomPriority, "mods/bloom.slang", "float4 ps_main() { return 2; }", true, {}});

    const auto ordered = mods.OrderedEnabledPasses();
    REQUIRE(ordered.size() == 2u);
    CHECK(ordered[0]->id == "mod.bloom"_id);
    CHECK(ordered[1]->id == "mod.crt"_id);

    rhi::ShaderCache cache;
    FrameGraph fg1;
    const auto injected1 = BuildAdvancedHd2dPipeline(fg1, device, scene, mods, cache);
    REQUIRE(injected1.has_value());
    CHECK(*injected1 == 2u);
    (void)fg1.Compile();
    const auto stats1 = fg1.Execute(device);
    CHECK(stats1.pass_count == 3u); // Hd2dForwardPlusAgx + 2 mod post passes

    // Hot-reload modified Slang post pass and verify < 100 ms + updated frame_hash!
    const auto t0 = std::chrono::steady_clock::now();
    cache.InvalidatePath("mods/crt.slang");
    mods.RegisterPass(
        ModPostPassDesc{"mod.crt"_id, kCrtPriority, "mods/crt.slang", "float4 ps_main() { return 0.5; }", true, {}});
    FrameGraph fg2;
    const auto injected2 = BuildAdvancedHd2dPipeline(fg2, device, scene, mods, cache);
    REQUIRE(injected2.has_value());
    (void)fg2.Compile();
    const auto stats2 = fg2.Execute(device);
    const auto t1 = std::chrono::steady_clock::now();
    const f64 reload_ms = std::chrono::duration<f64, std::milli>(t1 - t0).count();

    CHECK(stats1.frame_hash != stats2.frame_hash);
    CHECK(reload_ms < kHotReloadBudgetMs);

    std::cout << "[engine_client_advanced_render] slang_post_pass_hot_reload_ms=" << reload_ms << '\n';
}

TEST_CASE("advanced_render: shader_cache_compiles_real_glsl450_to_spirv_and_rejects_dxil") {
    const auto cache_dir = core::CreatePrivateTempDir("engine_spv_cache_");
    REQUIRE(cache_dir.has_value());

    const Str vs_glsl = R"(#version 450
layout(location = 0) in vec2 in_pos;
layout(location = 1) in vec4 in_color;
layout(location = 0) out vec4 out_color;
void main() {
    gl_Position = vec4(in_pos, 0.0, 1.0);
    out_color = in_color;
}
)";
    const Str fs_glsl = R"(#version 450
layout(location = 0) in vec4 in_color;
layout(location = 0) out vec4 frag_color;
void main() {
    frag_color = in_color;
}
)";

    const rhi::ShaderCompileRequest vs_req{"test.tri.vs"_id, "shaders/tri.vert",       vs_glsl,
                                           "main",           rhi::ShaderTarget::SpirV, rhi::ShaderStage::Vertex};
    const rhi::ShaderCompileRequest fs_req{"test.tri.fs"_id, "shaders/tri.frag",       fs_glsl,
                                           "main",           rhi::ShaderTarget::SpirV, rhi::ShaderStage::Fragment};

    // Cold compile via shaderc
    const auto t_cold0 = std::chrono::steady_clock::now();
    rhi::ShaderCache cache(*cache_dir);
    const auto vs_res = cache.CompileOrLoad(vs_req);
    const auto fs_res = cache.CompileOrLoad(fs_req);
    const auto t_cold1 = std::chrono::steady_clock::now();
    const f64 cold_ms = std::chrono::duration<f64, std::milli>(t_cold1 - t_cold0).count();

    REQUIRE_MESSAGE(vs_res.has_value(), (vs_res.has_value() ? "" : vs_res.error().c_str()));
    REQUIRE_MESSAGE(fs_res.has_value(), (fs_res.has_value() ? "" : fs_res.error().c_str()));
    CHECK(!vs_res->from_cache);
    CHECK(!fs_res->from_cache);
    VerifySpirvHeader(vs_res->ir_blob);
    VerifySpirvHeader(fs_res->ir_blob);
    ValidateSpirvWithTool(*cache_dir, vs_res->ir_blob, fs_res->ir_blob);

    // Disk .pso cache hit across fresh ShaderCache instance
    rhi::ShaderCache cold_reopen(*cache_dir);
    CHECK(cold_reopen.CacheDir() == *cache_dir);
    const auto t_hit0 = std::chrono::steady_clock::now();
    const auto vs_hit = cold_reopen.CompileOrLoad(vs_req);
    const auto fs_hit = cold_reopen.CompileOrLoad(fs_req);
    const auto t_hit1 = std::chrono::steady_clock::now();
    const f64 hit_ms = std::chrono::duration<f64, std::milli>(t_hit1 - t_hit0).count();
    REQUIRE(vs_hit.has_value());
    REQUIRE(fs_hit.has_value());
    CHECK(vs_hit->from_cache);
    CHECK(fs_hit->from_cache);
    CHECK(cold_reopen.CompileCount() == 0u);
    CHECK(cold_reopen.CacheHitCount() == 2u);
    CHECK(vs_hit->ir_blob == vs_res->ir_blob);
    CHECK(fs_hit->ir_blob == fs_res->ir_blob);

    // Changing shader source misses the disk cache and compiles fresh SPIR-V
    rhi::ShaderCompileRequest fs_mod_req = fs_req;
    fs_mod_req.source_code = R"(#version 450
layout(location = 0) in vec4 in_color;
layout(location = 0) out vec4 frag_color;
void main() {
    frag_color = vec4(in_color.rgb * 0.5, in_color.a);
}
)";
    const auto fs_mod = cold_reopen.CompileOrLoad(fs_mod_req);
    REQUIRE(fs_mod.has_value());
    CHECK(!fs_mod->from_cache);
    CHECK(fs_mod->content_hash != fs_res->content_hash);
    CHECK(cold_reopen.CompileCount() == 1u);

    // Invalid GLSL returns diagnostics
    const rhi::ShaderCompileRequest bad_req{
        "test.bad"_id, "shaders/bad.frag",       "#version 450\nvoid main() { syntax_error_here }\n",
        "main",        rhi::ShaderTarget::SpirV, rhi::ShaderStage::Fragment};
    const auto bad_res = cache.CompileOrLoad(bad_req);
    CHECK(!bad_res.has_value());
    CHECK(!bad_res.error().empty());

    // Dxil remains honestly unimplemented
    const rhi::ShaderCompileRequest dxil_req{"test.dxil"_id, "mods/test.slang", "float4 ps_main() { return 1; }",
                                             "ps_main", rhi::ShaderTarget::Dxil};
    const auto dxil_res = cache.CompileOrLoad(dxil_req);
    CHECK(!dxil_res.has_value());

    std::cout << "[engine_slang] shaderc_cold_vs_fs_ms=" << cold_ms << " disk_pso_hit_ms=" << hit_ms
              << " vs_bytes=" << vs_res->ir_blob.size() << " fs_bytes=" << fs_res->ir_blob.size() << '\n';

    std::error_code ec;
    std::filesystem::remove_all(*cache_dir, ec);
}

} // namespace
