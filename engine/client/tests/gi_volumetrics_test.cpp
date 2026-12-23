#include <engine/client/gi_volumetrics.hpp>
#include <engine/rhi/rhi.hpp>

#include <doctest/doctest.h>

namespace {

using namespace client;

[[nodiscard]] rhi::DeviceCapabilities MakeCaps(bool hdr, bool compute, bool depth_mrt, bool msaa4x, u32 samplers,
                                               bool constrained) {
    return rhi::DeviceCapabilities{
        .max_fragment_samplers = samplers,
        .supports_hdr_float = hdr,
        .supports_compute = compute,
        .supports_depth_mrt = depth_mrt,
        .supports_msaa_4x = msaa4x,
        .is_constrained_backend = constrained,
    };
}

} // namespace

TEST_CASE("gi_volumetrics gates 5-level GI, volumetrics, DoF, GTAO, SSR, bloom, and CMAA2 by FeatureTier") {
    LightingGiFrameConfig base{};
    base.shadow_quality = LightingQuality::Ultra;
    base.gi.enabled = true;
    base.gi.quality = LightingQuality::Ultra;
    base.gi.cascade_levels = kRadianceCascadeLevels;
    base.volumetrics.enabled = true;
    base.screen_space.enable_gtao = true;
    base.screen_space.enable_ssr_hiz = true;
    base.screen_space.enable_cmaa2 = true;
    base.screen_space.enable_bloom = true;
    base.screen_space.enable_dof_bokeh = true;

    // Basic tier disables all advanced passes.
    base.caps = MakeCaps(false, false, false, false, 8u, true);
    const LightingGiFrameConfig basic = ResolveLightingGiConfig(base);
    CHECK_FALSE(basic.shadow.enabled);
    CHECK_FALSE(basic.gi.enabled);
    CHECK_FALSE(basic.volumetrics.enabled);
    CHECK_FALSE(basic.screen_space.enable_gtao);
    CHECK_FALSE(basic.screen_space.enable_ssr_hiz);
    CHECK_FALSE(basic.screen_space.enable_cmaa2);
    CHECK_FALSE(basic.screen_space.enable_bloom);
    CHECK_FALSE(basic.screen_space.enable_dof_bokeh);

    // Standard tier (HDR only, no compute/depth MRT) keeps shadows + bloom, gates depth/compute passes.
    base.caps = MakeCaps(true, false, false, false, 8u, false);
    const LightingGiFrameConfig standard = ResolveLightingGiConfig(base);
    CHECK(standard.shadow.enabled);
    CHECK(standard.screen_space.enable_bloom);
    CHECK_FALSE(standard.gi.enabled);
    CHECK_FALSE(standard.volumetrics.enabled);
    CHECK_FALSE(standard.screen_space.enable_gtao);
    CHECK_FALSE(standard.screen_space.enable_ssr_hiz);
    CHECK_FALSE(standard.screen_space.enable_dof_bokeh);

    // Ultra tier enables all 5 Radiance Cascades and every screen-space effect.
    base.caps = MakeCaps(true, true, true, true, 16u, false);
    const LightingGiFrameConfig ultra = ResolveLightingGiConfig(base);
    CHECK(ultra.shadow.enabled);
    CHECK(ultra.gi.enabled);
    CHECK(ultra.gi.cascade_levels == 5u);
    CHECK(ultra.volumetrics.enabled);
    CHECK(ultra.screen_space.enable_gtao);
    CHECK(ultra.screen_space.enable_ssr_hiz);
    CHECK(ultra.screen_space.enable_cmaa2);
    CHECK(ultra.screen_space.enable_bloom);
    CHECK(ultra.screen_space.enable_dof_bokeh);
}

TEST_CASE("gi_volumetrics builds FrameGraph with dead-pass culling, aliasing telemetry, and RHI execution") {
    LightingGiFrameConfig cfg{};
    cfg.caps = MakeCaps(true, true, true, true, 16u, false);
    cfg.viewport_width = 1280u;
    cfg.viewport_height = 720u;
    cfg.shadow_quality = LightingQuality::Ultra;
    cfg.gi.quality = LightingQuality::Ultra;
    cfg.gi.cascade_levels = kRadianceCascadeLevels;

    // 1. Live pipeline (side_effect = true) aliases non-overlapping transients and executes cleanly.
    FrameGraph fg;
    const FGResourceHandle hdr = fg.CreateTexture(
        rhi::TextureDesc{cfg.viewport_width, cfg.viewport_height, 1u, rhi::TextureFormat::RGBA16Float, "scene_hdr"});
    const FGResourceHandle depth = fg.CreateTexture(
        rhi::TextureDesc{cfg.viewport_width, cfg.viewport_height, 1u, rhi::TextureFormat::D32Float, "scene_depth"});
    const FGResourceHandle emissive = fg.CreateTexture(rhi::TextureDesc{
        cfg.viewport_width, cfg.viewport_height, 1u, rhi::TextureFormat::RGBA16Float, "scene_emissive"});
    fg.AddPass(FGPassDesc{
        "scene_gbuffer",
        {{hdr, FGAccess::Write}, {depth, FGAccess::Write}, {emissive, FGAccess::Write}},
        false,
        [](rhi::Device& dev, rhi::CommandListHandle cmd) {
            dev.CmdBeginPass(cmd, rhi::RenderPassDesc{"scene_gbuffer", {}, {}, true, Vec4{0.0f}});
            dev.CmdEndPass(cmd);
        },
    });

    const LightingGiOutputs out = BuildLightingGiPipeline(fg, cfg, hdr, depth, emissive, 6u, true);
    CHECK(out.shadow_enabled);
    CHECK(out.gi_enabled);
    CHECK(out.active_cascades == 5u);
    CHECK(out.volumetrics_enabled);
    CHECK(out.dof_enabled);
    CHECK(out.gtao_enabled);
    CHECK(out.ssr_enabled);
    CHECK(out.bloom_enabled);
    CHECK(out.cmaa2_enabled);
    CHECK(out.final_hdr.Valid());

    const FGCompileResult compiled = fg.Compile();
    CHECK(compiled.culled_passes == 0u);
    CHECK(compiled.alive_passes == compiled.total_passes);
    CHECK(compiled.derived_barriers > 0u);
    CHECK(compiled.aliased_resources > 0u);
    CHECK(compiled.physical_slots < 16u);
    CHECK(compiled.logical_bytes > compiled.aliased_bytes);
    CHECK(compiled.saved_bytes == (compiled.logical_bytes - compiled.aliased_bytes));

    rhi::Device device;
    const rhi::FrameStats stats = fg.Execute(device);
    CHECK(stats.pass_count == compiled.alive_passes);
    CHECK(stats.barrier_count == compiled.derived_barriers);

    // 2. Unreferenced lighting/GI graph (side_effect = false) culls every dead pass cleanly.
    FrameGraph dead_fg;
    const FGResourceHandle d_hdr =
        dead_fg.CreateTexture(rhi::TextureDesc{640u, 360u, 1u, rhi::TextureFormat::RGBA16Float, "hdr"});
    const FGResourceHandle d_depth =
        dead_fg.CreateTexture(rhi::TextureDesc{640u, 360u, 1u, rhi::TextureFormat::D32Float, "depth"});
    const FGResourceHandle d_em =
        dead_fg.CreateTexture(rhi::TextureDesc{640u, 360u, 1u, rhi::TextureFormat::RGBA16Float, "emissive"});
    cfg.viewport_width = 640u;
    cfg.viewport_height = 360u;
    (void)BuildLightingGiPipeline(dead_fg, cfg, d_hdr, d_depth, d_em, 4u, false);
    const FGCompileResult dead_compiled = dead_fg.Compile();
    CHECK(dead_compiled.alive_passes == 0u);
    CHECK(dead_compiled.culled_passes == dead_compiled.total_passes);
    CHECK(dead_compiled.culled_passes > 0u);
}

TEST_CASE("gi_volumetrics individual pass builders respect disabled configs and preserve volumetrics without bloom") {
    FrameGraph fg;
    ShadowAtlasConfig off_shadow{};
    off_shadow.enabled = false;
    CHECK_FALSE(BuildShadowAtlasPass(fg, off_shadow, 4u).Valid());

    RadianceCascadesPassConfig off_gi{};
    off_gi.enabled = false;
    CHECK_FALSE(BuildRadianceCascadesGiPass(fg, off_gi, {}, {}, {}, 640u, 360u).Valid());

    VolumetricConfig off_vol{};
    off_vol.enabled = false;
    CHECK_FALSE(BuildVolumetricScatteringPass(fg, off_vol, {}, {}, {}, 640u, 360u).Valid());

    const FGResourceHandle hdr =
        fg.CreateTexture(rhi::TextureDesc{640u, 360u, 1u, rhi::TextureFormat::RGBA16Float, "hdr"});
    const FGResourceHandle depth =
        fg.CreateTexture(rhi::TextureDesc{640u, 360u, 1u, rhi::TextureFormat::D32Float, "depth"});
    VolumetricConfig on_vol{};
    on_vol.enabled = true;
    const FGResourceHandle vol = BuildVolumetricScatteringPass(fg, on_vol, depth, {}, {}, 640u, 360u);
    REQUIRE(vol.Valid());

    ScreenSpaceEffectsConfig no_bloom{};
    no_bloom.enable_bloom = false;
    no_bloom.enable_cmaa2 = false;
    no_bloom.enable_dof_bokeh = false;
    no_bloom.enable_gtao = false;
    no_bloom.enable_ssr_hiz = false;
    const FGResourceHandle final_tex = BuildDofAndScreenSpacePass(fg, no_bloom, hdr, depth, vol, 640u, 360u, true);
    CHECK(final_tex.Valid());

    const FGCompileResult compiled = fg.Compile();
    CHECK(compiled.culled_passes == 0u);
    CHECK(compiled.alive_passes == 3u);
}
