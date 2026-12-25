#include <engine/client/gi_volumetrics.hpp>

#include <algorithm>
#include <array>
#include <cstring>
#include <utility>

namespace client {

namespace {

constexpr u32 kFullscreenTriVerts = 3u;
constexpr u32 kMinTargetDim = 1u;
constexpr u32 kHalfDivisor = 2u;
constexpr u32 kStandardCascadeCap = 3u;
constexpr u32 kHighCascadeCap = 4u;
constexpr u32 kStandardRayStepsCap = 8u;
constexpr usize kMaxAuxAccesses = 3u;
constexpr usize kMaxOutAccesses = 4u;
constexpr usize kMaxCascadeAccesses = 5u;
constexpr std::array<StrView, kRadianceCascadeLevels> kCascadeResNames{"rc_c0", "rc_c1", "rc_c2", "rc_c3", "rc_c4"};
constexpr std::array<StrView, kRadianceCascadeLevels> kCascadePassNames{"rc_pass_0", "rc_pass_1", "rc_pass_2",
                                                                        "rc_pass_3", "rc_pass_4"};

[[nodiscard]] u32 HalfDim(u32 dim) noexcept {
    return std::max(kMinTargetDim, (dim + 1u) / kHalfDivisor);
}

void AddFullscreenPass(FrameGraph& fg, StrView name, Span<const FGResourceAccess> accesses, bool side_effect,
                       rhi::PipelineHandle pso) {
    char* name_copy = !name.empty() ? fg.ActiveArena().AllocNoZero<char>(name.size()) : nullptr;
    StrView pass_name{};
    if (name_copy != nullptr) {
        std::memcpy(name_copy, name.data(), name.size());
        pass_name = StrView{name_copy, name.size()};
    }
    fg.AddPass(FGPassDesc{
        pass_name,
        accesses,
        side_effect,
        fg.AllocCallback([pass_name, pso](rhi::Device& dev, rhi::CommandListHandle cmd) {
            dev.CmdBeginPass(cmd, rhi::RenderPassDesc{pass_name, {}, {}, false, Vec4{0.0f}});
            if (pso.Valid()) dev.CmdBindPipeline(cmd, pso);
            dev.CmdDraw(cmd, kFullscreenTriVerts, 1u);
            dev.CmdEndPass(cmd);
        }),
    });
}

void AddHalfAndFullEffectPass(FrameGraph& fg, FGResourceHandle& current, FGResourceHandle scene_depth,
                              FGResourceHandle extra_read, u32 width, u32 height, rhi::PipelineHandle pso,
                              StrView half_tex, StrView full_tex, StrView half_pass, StrView full_pass) {
    const u32 half_w = HalfDim(width);
    const u32 half_h = HalfDim(height);
    const FGResourceHandle aux =
        fg.CreateTexture(rhi::TextureDesc{half_w, half_h, 1u, rhi::TextureFormat::RGBA16Float, Str(half_tex)});
    std::array<FGResourceAccess, kMaxAuxAccesses> aux_acc{};
    usize aux_count = 0u;
    aux_acc[aux_count++] = FGResourceAccess{current, FGAccess::Read};
    aux_acc[aux_count++] = FGResourceAccess{aux, FGAccess::Write};
    if (scene_depth.Valid()) aux_acc[aux_count++] = FGResourceAccess{scene_depth, FGAccess::Read};
    AddFullscreenPass(fg, half_pass, Span<const FGResourceAccess>{aux_acc.data(), aux_count}, false, pso);

    const FGResourceHandle out =
        fg.CreateTexture(rhi::TextureDesc{width, height, 1u, rhi::TextureFormat::RGBA16Float, Str(full_tex)});
    std::array<FGResourceAccess, kMaxOutAccesses> out_acc{};
    usize out_count = 0u;
    out_acc[out_count++] = FGResourceAccess{current, FGAccess::Read};
    out_acc[out_count++] = FGResourceAccess{aux, FGAccess::Read};
    out_acc[out_count++] = FGResourceAccess{out, FGAccess::Write};
    if (extra_read.Valid()) out_acc[out_count++] = FGResourceAccess{extra_read, FGAccess::Read};
    AddFullscreenPass(fg, full_pass, Span<const FGResourceAccess>{out_acc.data(), out_count}, false, pso);
    current = out;
}

void AddFinalScreenSpaceSink(FrameGraph& fg, FGResourceHandle& current, FGResourceHandle volumetric_tex, bool has_bloom,
                             u32 width, u32 height, bool enable_cmaa2, bool mark_side_effect,
                             rhi::PipelineHandle cmaa2_pso, rhi::PipelineHandle fallback_pso) {
    if (!enable_cmaa2 && !mark_side_effect) return;
    const StrView tex_name = enable_cmaa2 ? StrView{"cmaa2_out"} : StrView{"gi_final_out"};
    const StrView pass_name = enable_cmaa2 ? StrView{"ss_cmaa2"} : StrView{"gi_sink"};
    const FGResourceHandle out =
        fg.CreateTexture(rhi::TextureDesc{width, height, 1u, rhi::TextureFormat::RGBA16Float, Str(tex_name)});
    std::array<FGResourceAccess, kMaxAuxAccesses> acc{};
    usize acc_count = 0u;
    acc[acc_count++] = FGResourceAccess{current, FGAccess::Read};
    acc[acc_count++] = FGResourceAccess{out, FGAccess::Write};
    if (!has_bloom && volumetric_tex.Valid()) acc[acc_count++] = FGResourceAccess{volumetric_tex, FGAccess::Read};
    AddFullscreenPass(fg, pass_name, Span<const FGResourceAccess>{acc.data(), acc_count}, mark_side_effect,
                      enable_cmaa2 ? cmaa2_pso : fallback_pso);
    current = out;
}

void DisableAllFeatures(LightingGiFrameConfig& out) noexcept {
    out.shadow.enabled = false;
    out.gi.enabled = false;
    out.gi.cascade_levels = 0u;
    out.volumetrics.enabled = false;
    out.screen_space.enable_gtao = false;
    out.screen_space.enable_ssr_hiz = false;
    out.screen_space.enable_cmaa2 = false;
    out.screen_space.enable_bloom = false;
    out.screen_space.enable_dof_bokeh = false;
}

} // namespace

LightingGiFrameConfig ResolveLightingGiConfig(const LightingGiFrameConfig& cfg) noexcept {
    LightingGiFrameConfig out = cfg;
    const rhi::FeatureTier tier = rhi::ClassifyFeatureTier(cfg.caps);

    out.shadow = ResolveShadowAtlasConfig(cfg.shadow_quality, cfg.caps);
    if (tier == rhi::FeatureTier::Basic) {
        DisableAllFeatures(out);
        return out;
    }

    if (!cfg.caps.supports_hdr_float) {
        out.gi.enabled = false;
        out.gi.cascade_levels = 0u;
        out.volumetrics.enabled = false;
        out.screen_space.enable_bloom = false;
        out.screen_space.enable_ssr_hiz = false;
    }
    if (!cfg.caps.supports_depth_mrt) {
        out.volumetrics.enabled = false;
        out.screen_space.enable_gtao = false;
        out.screen_space.enable_ssr_hiz = false;
        out.screen_space.enable_dof_bokeh = false;
    }
    if (!cfg.caps.supports_compute) {
        out.gi.enabled = false;
        out.gi.cascade_levels = 0u;
    }

    if (out.gi.enabled) {
        u32 cap = kRadianceCascadeLevels;
        if (tier == rhi::FeatureTier::Standard) cap = kStandardCascadeCap;
        if (tier == rhi::FeatureTier::High && out.gi.quality < LightingQuality::Ultra) cap = kHighCascadeCap;
        out.gi.cascade_levels = std::clamp(out.gi.cascade_levels, 1u, cap);
    }
    if (out.volumetrics.enabled && tier == rhi::FeatureTier::Standard) {
        out.volumetrics.ray_steps = std::min(out.volumetrics.ray_steps, kStandardRayStepsCap);
    }
    return out;
}

FGResourceHandle BuildShadowAtlasPass(FrameGraph& fg, const ShadowAtlasConfig& cfg, u32 light_count,
                                      rhi::PipelineHandle pso) {
    if (!cfg.enabled || cfg.atlas_size_px == 0u) return {};
    const FGResourceHandle atlas = fg.CreateTexture(
        rhi::TextureDesc{cfg.atlas_size_px, cfg.atlas_size_px, 1u, rhi::TextureFormat::D32Float, "shadow_atlas"});
    const u32 draws = std::max(1u, light_count);
    fg.AddPass("shadow_atlas_depth", {{atlas, FGAccess::Write}}, false,
               fg.AllocCallback([pso, draws](rhi::Device& dev, rhi::CommandListHandle cmd) {
                   dev.CmdBeginPass(cmd, rhi::RenderPassDesc{"shadow_atlas_depth", {}, {}, true, Vec4{1.0f}});
                   if (pso.Valid()) dev.CmdBindPipeline(cmd, pso);
                   dev.CmdDraw(cmd, kFullscreenTriVerts, draws);
                   dev.CmdEndPass(cmd);
               }));
    return atlas;
}

FGResourceHandle BuildRadianceCascadesGiPass(FrameGraph& fg, const RadianceCascadesPassConfig& cfg,
                                             FGResourceHandle scene_depth, FGResourceHandle scene_emissive,
                                             FGResourceHandle shadow_atlas, u32 target_width, u32 target_height) {
    if (!cfg.enabled || cfg.cascade_levels == 0u || target_width == 0u || target_height == 0u) return {};
    const u32 levels = std::clamp(cfg.cascade_levels, 1u, kRadianceCascadeLevels);
    const u32 half_w = HalfDim(target_width);
    const u32 half_h = HalfDim(target_height);

    FGResourceHandle prev_cascade{};
    for (u32 i = 0u; i < levels; ++i) {
        const u32 level_idx = levels - 1u - i;
        const FGResourceHandle out = fg.CreateTexture(
            rhi::TextureDesc{half_w, half_h, 1u, rhi::TextureFormat::RGBA16Float, Str(kCascadeResNames[level_idx])});

        std::array<FGResourceAccess, kMaxCascadeAccesses> accesses{};
        usize acc_count = 0u;
        accesses[acc_count++] = FGResourceAccess{out, FGAccess::Write};
        if (scene_depth.Valid()) accesses[acc_count++] = FGResourceAccess{scene_depth, FGAccess::Read};
        if (scene_emissive.Valid()) accesses[acc_count++] = FGResourceAccess{scene_emissive, FGAccess::Read};
        if (shadow_atlas.Valid()) accesses[acc_count++] = FGResourceAccess{shadow_atlas, FGAccess::Read};
        if (prev_cascade.Valid()) accesses[acc_count++] = FGResourceAccess{prev_cascade, FGAccess::Read};

        AddFullscreenPass(fg, kCascadePassNames[level_idx], Span<const FGResourceAccess>{accesses.data(), acc_count},
                          false, cfg.pipeline);
        prev_cascade = out;
    }
    return prev_cascade;
}

FGResourceHandle BuildVolumetricScatteringPass(FrameGraph& fg, const VolumetricConfig& cfg,
                                               FGResourceHandle scene_depth, FGResourceHandle shadow_atlas,
                                               FGResourceHandle gi_radiance, u32 target_width, u32 target_height) {
    if (!cfg.enabled || target_width == 0u || target_height == 0u) return {};
    const u32 half_w = HalfDim(target_width);
    const u32 half_h = HalfDim(target_height);

    const FGResourceHandle froxel_grid =
        fg.CreateTexture(rhi::TextureDesc{half_w, half_h, 1u, rhi::TextureFormat::RGBA16Float, "vol_froxel"});
    std::array<FGResourceAccess, kMaxOutAccesses> froxel_acc{};
    usize froxel_count = 0u;
    froxel_acc[froxel_count++] = FGResourceAccess{froxel_grid, FGAccess::Write};
    if (scene_depth.Valid()) froxel_acc[froxel_count++] = FGResourceAccess{scene_depth, FGAccess::Read};
    if (shadow_atlas.Valid()) froxel_acc[froxel_count++] = FGResourceAccess{shadow_atlas, FGAccess::Read};
    if (gi_radiance.Valid()) froxel_acc[froxel_count++] = FGResourceAccess{gi_radiance, FGAccess::Read};
    AddFullscreenPass(fg, "vol_inject", Span<const FGResourceAccess>{froxel_acc.data(), froxel_count}, false,
                      cfg.pipeline);

    const FGResourceHandle resolved =
        fg.CreateTexture(rhi::TextureDesc{half_w, half_h, 1u, rhi::TextureFormat::RGBA16Float, "vol_scatter"});
    std::array<FGResourceAccess, kMaxAuxAccesses> res_acc{};
    usize res_count = 0u;
    res_acc[res_count++] = FGResourceAccess{froxel_grid, FGAccess::Read};
    res_acc[res_count++] = FGResourceAccess{resolved, FGAccess::Write};
    if (scene_depth.Valid()) res_acc[res_count++] = FGResourceAccess{scene_depth, FGAccess::Read};
    AddFullscreenPass(fg, "vol_rays", Span<const FGResourceAccess>{res_acc.data(), res_count}, false, cfg.pipeline);
    return resolved;
}

FGResourceHandle BuildDofAndScreenSpacePass(FrameGraph& fg, const ScreenSpaceEffectsConfig& cfg,
                                            FGResourceHandle hdr_color, FGResourceHandle scene_depth,
                                            FGResourceHandle volumetric_tex, u32 target_width, u32 target_height,
                                            bool mark_side_effect) {
    if (target_width == 0u || target_height == 0u) return hdr_color;
    FGResourceHandle current = hdr_color;
    if (cfg.enable_gtao) {
        AddHalfAndFullEffectPass(fg, current, scene_depth, {}, target_width, target_height, cfg.gtao_pipeline,
                                 "gtao_ao", "hdr_after_gtao", "screen_space_gtao", "screen_space_gtao_apply");
    }
    if (cfg.enable_ssr_hiz) {
        AddHalfAndFullEffectPass(fg, current, scene_depth, {}, target_width, target_height, cfg.ssr_pipeline, "ssr_hiz",
                                 "hdr_after_ssr", "screen_space_ssr_hiz", "screen_space_ssr_composite");
    }
    if (cfg.enable_dof_bokeh) {
        AddHalfAndFullEffectPass(fg, current, scene_depth, {}, target_width, target_height, cfg.dof_pipeline, "dof_coc",
                                 "dof_bokeh", "dof_bokeh_coc", "dof_bokeh_gather");
    }
    if (cfg.enable_bloom) {
        AddHalfAndFullEffectPass(fg, current, {}, volumetric_tex, target_width, target_height, cfg.bloom_pipeline,
                                 "bloom_hdr", "hdr_bloom", "ss_bloom", "ss_bloom_comp");
    }
    AddFinalScreenSpaceSink(fg, current, volumetric_tex, cfg.enable_bloom, target_width, target_height,
                            cfg.enable_cmaa2, mark_side_effect, cfg.cmaa2_pipeline, cfg.bloom_pipeline);
    return current;
}

LightingGiOutputs BuildLightingGiPipeline(FrameGraph& fg, const LightingGiFrameConfig& cfg, FGResourceHandle hdr_color,
                                          FGResourceHandle scene_depth, FGResourceHandle scene_emissive,
                                          u32 light_count, bool mark_side_effect) {
    const LightingGiFrameConfig resolved = ResolveLightingGiConfig(cfg);
    LightingGiOutputs out{};
    out.shadow_enabled = resolved.shadow.enabled;
    out.gi_enabled = resolved.gi.enabled;
    out.volumetrics_enabled = resolved.volumetrics.enabled;
    out.dof_enabled = resolved.screen_space.enable_dof_bokeh;
    out.gtao_enabled = resolved.screen_space.enable_gtao;
    out.ssr_enabled = resolved.screen_space.enable_ssr_hiz;
    out.bloom_enabled = resolved.screen_space.enable_bloom;
    out.cmaa2_enabled = resolved.screen_space.enable_cmaa2;
    out.active_cascades = resolved.gi.enabled ? resolved.gi.cascade_levels : 0u;

    out.shadow_atlas = BuildShadowAtlasPass(fg, resolved.shadow, light_count);
    out.gi_radiance = BuildRadianceCascadesGiPass(fg, resolved.gi, scene_depth, scene_emissive, out.shadow_atlas,
                                                  resolved.viewport_width, resolved.viewport_height);
    out.volumetrics = BuildVolumetricScatteringPass(fg, resolved.volumetrics, scene_depth, out.shadow_atlas,
                                                    out.gi_radiance, resolved.viewport_width, resolved.viewport_height);
    out.final_hdr = BuildDofAndScreenSpacePass(fg, resolved.screen_space, hdr_color, scene_depth, out.volumetrics,
                                               resolved.viewport_width, resolved.viewport_height, mark_side_effect);
    return out;
}

} // namespace client
