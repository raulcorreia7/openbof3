#pragma once

// FrameGraph pass builders for 5-level Radiance Cascades GI, froxel + screen-space volumetric scattering,
// 2-pass bokeh Depth of Field, and screen-space effects (GTAO, Hi-Z SSR, CMAA2, Bloom) with FeatureTier gating.

#include <engine/base/math.hpp>
#include <engine/client/frame_graph.hpp>
#include <engine/client/hd2d_post.hpp>
#include <engine/client/shadow_atlas.hpp>
#include <engine/rhi/types.hpp>

namespace client {

using core::f32;
using core::u32;

inline constexpr u32 kRadianceCascadeLevels = 5u;
inline constexpr u32 kRadianceBaseRaysPerProbe = 8u;
inline constexpr u32 kDefaultFroxelWidth = 160u;
inline constexpr u32 kDefaultFroxelHeight = 90u;
inline constexpr u32 kDefaultFroxelSlices = 64u;
inline constexpr u32 kDefaultVolumetricRaySteps = 16u;
inline constexpr f32 kDefaultVolumetricAnisotropy = 0.62f;
inline constexpr f32 kDefaultVolumetricDensity = 0.045f;
inline constexpr f32 kDefaultSsrThickness = 0.05f;
inline constexpr u32 kDefaultSsrSteps = 24u;
inline constexpr u32 kDefaultGtaoDirections = 8u;

struct RadianceCascadesPassConfig {
    bool enabled = true;
    LightingQuality quality = LightingQuality::Medium;
    u32 cascade_levels = kRadianceCascadeLevels;
    u32 rays_per_probe = kRadianceBaseRaysPerProbe;
    f32 emissive_gain = 1.0f;
    rhi::PipelineHandle pipeline{};
};

struct VolumetricConfig {
    bool enabled = true;
    EffectIntensity light_shafts = EffectIntensity::Balanced;
    EffectIntensity depth_fog = EffectIntensity::Balanced;
    u32 froxel_width = kDefaultFroxelWidth;
    u32 froxel_height = kDefaultFroxelHeight;
    u32 froxel_slices = kDefaultFroxelSlices;
    u32 ray_steps = kDefaultVolumetricRaySteps;
    f32 anisotropy_g = kDefaultVolumetricAnisotropy;
    f32 density = kDefaultVolumetricDensity;
    rhi::PipelineHandle pipeline{};
};

struct ScreenSpaceEffectsConfig {
    bool enable_gtao = true;
    bool enable_ssr_hiz = true;
    bool enable_cmaa2 = true;
    bool enable_bloom = true;
    bool enable_dof_bokeh = true;
    LightingQuality ambient_occlusion = LightingQuality::Medium;
    EffectIntensity bloom_tier = EffectIntensity::Balanced;
    EffectIntensity dof_tier = EffectIntensity::Balanced;
    EffectIntensity water_effects = EffectIntensity::Balanced;
    u32 ssr_steps = kDefaultSsrSteps;
    f32 ssr_thickness = kDefaultSsrThickness;
    u32 gtao_directions = kDefaultGtaoDirections;
    rhi::PipelineHandle dof_pipeline{};
    rhi::PipelineHandle gtao_pipeline{};
    rhi::PipelineHandle ssr_pipeline{};
    rhi::PipelineHandle bloom_pipeline{};
    rhi::PipelineHandle cmaa2_pipeline{};
};

struct LightingGiFrameConfig {
    rhi::DeviceCapabilities caps{};
    u32 viewport_width = kDefaultHd2dTargetWidth;
    u32 viewport_height = kDefaultHd2dTargetHeight;
    LightingQuality shadow_quality = LightingQuality::Medium;
    ShadowAtlasConfig shadow{};
    RadianceCascadesPassConfig gi{};
    VolumetricConfig volumetrics{};
    ScreenSpaceEffectsConfig screen_space{};
};

struct LightingGiOutputs {
    FGResourceHandle shadow_atlas{};
    FGResourceHandle gi_radiance{};
    FGResourceHandle volumetrics{};
    FGResourceHandle final_hdr{};
    u32 active_cascades = 0u;
    bool shadow_enabled = false;
    bool gi_enabled = false;
    bool volumetrics_enabled = false;
    bool dof_enabled = false;
    bool gtao_enabled = false;
    bool ssr_enabled = false;
    bool bloom_enabled = false;
    bool cmaa2_enabled = false;
};

// Gates shadow atlas, 5-level Radiance Cascades GI, volumetrics, DoF, GTAO, Hi-Z SSR, Bloom, and CMAA2 by FeatureTier.
[[nodiscard]] LightingGiFrameConfig ResolveLightingGiConfig(const LightingGiFrameConfig& cfg) noexcept;

// Adds the directional/point shadow atlas depth pass into the FrameGraph.
[[nodiscard]] FGResourceHandle BuildShadowAtlasPass(FrameGraph& fg, const ShadowAtlasConfig& cfg, u32 light_count,
                                                    rhi::PipelineHandle pso = {});

// Adds the 5-level (configurable 1..5) Radiance Cascades GI merge chain into the FrameGraph.
[[nodiscard]] FGResourceHandle BuildRadianceCascadesGiPass(FrameGraph& fg, const RadianceCascadesPassConfig& cfg,
                                                           FGResourceHandle scene_depth,
                                                           FGResourceHandle scene_emissive,
                                                           FGResourceHandle shadow_atlas, u32 target_width,
                                                           u32 target_height);

// Adds the froxel grid injection + screen-space volumetric scattering pass into the FrameGraph.
[[nodiscard]] FGResourceHandle BuildVolumetricScatteringPass(FrameGraph& fg, const VolumetricConfig& cfg,
                                                             FGResourceHandle scene_depth,
                                                             FGResourceHandle shadow_atlas,
                                                             FGResourceHandle gi_radiance, u32 target_width,
                                                             u32 target_height);

// Adds 2-pass bokeh DoF (CoC + bokeh gather) and screen-space effects (GTAO, Hi-Z SSR, Bloom, CMAA2).
[[nodiscard]] FGResourceHandle BuildDofAndScreenSpacePass(FrameGraph& fg, const ScreenSpaceEffectsConfig& cfg,
                                                          FGResourceHandle hdr_color, FGResourceHandle scene_depth,
                                                          FGResourceHandle volumetric_tex, u32 target_width,
                                                          u32 target_height, bool mark_side_effect = true);

// Convenience builder wiring all tier-gated lighting, GI, volumetric, DoF, and screen-space passes into FrameGraph.
[[nodiscard]] LightingGiOutputs BuildLightingGiPipeline(FrameGraph& fg, const LightingGiFrameConfig& cfg,
                                                        FGResourceHandle hdr_color, FGResourceHandle scene_depth,
                                                        FGResourceHandle scene_emissive, u32 light_count,
                                                        bool mark_side_effect = true);

} // namespace client
