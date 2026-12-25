#include <engine/client/nextgen_pipeline.hpp>

#include <algorithm>
#include <cstring>
#include <utility>

namespace client {

#ifdef ENGINE_HAS_NEXTGEN_FX
namespace {

constexpr u32 kFullscreenTriVerts = 3u;
constexpr u32 kDefaultVsmTableDim = 128u;
constexpr u32 kMaxVsmPoolExtent = 512u;

void AddSimpleGraphicsPass(FrameGraph& fg, StrView name, std::initializer_list<FGResourceAccess> accesses,
                           bool side_effect = false) {
    char* copy = !name.empty() ? fg.ActiveArena().AllocNoZero<char>(name.size()) : nullptr;
    StrView pass_name{};
    if (copy != nullptr) {
        std::memcpy(copy, name.data(), name.size());
        pass_name = StrView{copy, name.size()};
    }
    fg.AddPass(pass_name, accesses, side_effect,
               fg.AllocCallback([pass_name](rhi::Device& dev, rhi::CommandListHandle cmd) {
                   dev.CmdBeginPass(cmd, rhi::RenderPassDesc{pass_name, {}, {}, false, Vec4{0.0f}});
                   dev.CmdDraw(cmd, kFullscreenTriVerts, 1u);
                   dev.CmdEndPass(cmd);
               }));
}

[[nodiscard]] LightingGiFrameConfig BuildGiConfig(const NextGenConfig& cfg, const Hd2dPostConfig& post,
                                                  bool allow_shadow_atlas, bool allow_gi) noexcept {
    LightingGiFrameConfig gi{};
    gi.caps = cfg.caps;
    gi.viewport_width = cfg.viewport_width;
    gi.viewport_height = cfg.viewport_height;
    gi.shadow_quality = allow_shadow_atlas ? post.soft_shadows : LightingQuality::Off;
    gi.shadow = ResolveShadowAtlasConfig(gi.shadow_quality, cfg.caps);
    gi.gi.enabled = allow_gi && post.radiance_cascades > LightingQuality::Off;
    gi.gi.quality = post.radiance_cascades;
    gi.gi.cascade_levels = kRadianceCascadeLevels;
    gi.volumetrics.enabled =
        allow_gi && (post.light_shafts > EffectIntensity::Off || post.depth_fog > EffectIntensity::Off);
    gi.volumetrics.light_shafts = post.light_shafts;
    gi.volumetrics.depth_fog = post.depth_fog;
    gi.screen_space.enable_gtao = allow_gi && post.ambient_occlusion > LightingQuality::Off;
    gi.screen_space.enable_ssr_hiz = allow_gi && post.water_effects > EffectIntensity::Off;
    gi.screen_space.enable_cmaa2 = allow_gi && post.scene_detail >= EffectIntensity::Balanced;
    gi.screen_space.enable_bloom = allow_gi && post.bloom.enabled && post.bloom_tier > EffectIntensity::Off;
    gi.screen_space.enable_dof_bokeh = allow_gi && post.dof.enabled && post.depth_of_field_tier > EffectIntensity::Off;
    gi.screen_space.ambient_occlusion = post.ambient_occlusion;
    gi.screen_space.bloom_tier = post.bloom_tier;
    gi.screen_space.dof_tier = post.depth_of_field_tier;
    gi.screen_space.water_effects = post.water_effects;
    return gi;
}

} // namespace
#endif

FGCompileResult NextGenPipeline::RebuildFrameGraph() {
    m_frame_graph.Reset();
#ifdef ENGINE_HAS_NEXTGEN_FX
    m_gi_outputs = {};
    const bool want_vsm = m_vsm && m_vsm->Enabled();
    const bool want_atlas = m_shadow_atlas && m_shadow_backend == ShadowBackendKind::ShadowAtlas;
    const bool want_gi = IsSubsystemEnabled(NextGenSubsystem::LightingGi);
    if (!want_vsm && !want_atlas && !want_gi) {
        m_compile_result = m_frame_graph.Compile();
        m_report.graph_stats = m_compile_result;
        m_report.gi_outputs = m_gi_outputs;
        return m_compile_result;
    }

    const u32 width = std::max(1u, m_config.viewport_width);
    const u32 height = std::max(1u, m_config.viewport_height);
    const FGResourceHandle scene_hdr =
        m_frame_graph.CreateTexture(rhi::TextureDesc{width, height, 1u, rhi::TextureFormat::RGBA16Float, "scene_hdr"});
    const FGResourceHandle scene_depth =
        m_frame_graph.CreateTexture(rhi::TextureDesc{width, height, 1u, rhi::TextureFormat::D32Float, "scene_depth"});
    const FGResourceHandle scene_emissive = m_frame_graph.CreateTexture(
        rhi::TextureDesc{width, height, 1u, rhi::TextureFormat::RGBA16Float, "scene_emissive"});

    AddSimpleGraphicsPass(
        m_frame_graph, "nextgen_scene_base",
        {{scene_hdr, FGAccess::Write}, {scene_depth, FGAccess::Write}, {scene_emissive, FGAccess::Write}});

    FGResourceHandle lit_hdr = scene_hdr;
    if (want_vsm) {
        const u32 table_dim = std::max(1u, std::min(m_vsm->Config().pages_per_axis, kDefaultVsmTableDim));
        const u32 pool_dim = std::clamp(m_vsm->Config().atlas_pages_per_axis * kDefaultVsmTableDim, kVsmPoolTexDimMin,
                                        kMaxVsmPoolExtent);
        const FGResourceHandle vsm_table = m_frame_graph.CreateTexture(
            rhi::TextureDesc{table_dim, table_dim, 1u, rhi::TextureFormat::R32Uint, "vsm_page_table"});
        const FGResourceHandle vsm_pool = m_frame_graph.CreateTexture(
            rhi::TextureDesc{pool_dim, pool_dim, 1u, rhi::TextureFormat::D32Float, "vsm_pool"});
        AddSimpleGraphicsPass(
            m_frame_graph, "vsm_page_resolve",
            {{scene_depth, FGAccess::Read}, {vsm_table, FGAccess::Write}, {vsm_pool, FGAccess::Write}});
        lit_hdr = m_frame_graph.CreateTexture(
            rhi::TextureDesc{width, height, 1u, rhi::TextureFormat::RGBA16Float, "vsm_lit_hdr"});
        AddSimpleGraphicsPass(m_frame_graph, "vsm_shadow_apply",
                              {{scene_hdr, FGAccess::Read},
                               {vsm_table, FGAccess::Read},
                               {vsm_pool, FGAccess::Read},
                               {lit_hdr, FGAccess::Write}});
    }

    const LightingGiFrameConfig gi_cfg = BuildGiConfig(m_config, m_effective_post, want_atlas, want_gi);
    m_gi_outputs = BuildLightingGiPipeline(m_frame_graph, gi_cfg, lit_hdr, scene_depth, scene_emissive,
                                           m_config.active_light_count, true);
    m_compile_result = m_frame_graph.Compile();
    m_report.graph_stats = m_compile_result;
    m_report.gi_outputs = m_gi_outputs;
    return m_compile_result;
#else
    m_compile_result = m_frame_graph.Compile();
    m_report.graph_stats = m_compile_result;
    return m_compile_result;
#endif
}

FGCompileResult NextGenPipeline::CompileFrameGraph() {
    m_compile_result = m_frame_graph.Compile();
    m_report.graph_stats = m_compile_result;
    return m_compile_result;
}

rhi::FrameStats NextGenPipeline::ExecuteFrameGraph(rhi::Device& device) {
    if (m_compile_result.alive_passes == 0u) return {};
    return m_frame_graph.Execute(device);
}

} // namespace client
