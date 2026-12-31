#pragma once

#include "renderer_internal.hpp"

namespace client::internal {

struct SceneShaderSources {
    Str vertex;
    Str world_vertex;
    Str world_vertex_precise;
    Str world_frag_normal;
    Str world_frag_cutout;
    Str world_frag_flash;
    Str world_frag_flash_cutout;
    Str world_frag_hd_normal;
    Str world_frag_hd_cutout;
    Str world_frag_hd_flash;
    Str world_frag_hd_flash_cutout;
    Str frag_normal;
    Str frag_cutout;
    Str frag_flash;
    Str frag_flash_cutout;
    Str frag_mask;
    Str frag_mask_cutout;
    Str frag_present;
    Str frag_hd_normal;
    Str frag_hd_cutout;
    Str frag_hd_flash;
    Str frag_hd_flash_cutout;
    Str frag_hd_mask;
    Str frag_hd_mask_cutout;
    Str fullscreen_vert;
    Str comp_light_rc;
    Str frag_light_ao_shadow;
    Str vert_shadow_cast;
    Str frag_shadow_cast;
    Str vert_shadow_atlas;
    Str frag_shadow_atlas;
    Str frag_shadow_atlas_r32;
    Str frag_bloom_extract;
    Str frag_bloom_blur;
    Str frag_hd2d_composite;
    Str frag_hd2d_composite_aura;
    Str frag_aura_seed_bg;
    Str frag_aura_seed_actor;
    Str frag_aura_field;
    Str frag_aura_resolve;
    StrID present_id{};
    cstr present_path = nullptr;
};

struct ExtraSceneShaderBlobs {
    WorldShaderBlobs world_precise{};
    std::vector<byte> comp_light_rc{};
    std::vector<byte> frag_light_ao_shadow{};
    std::vector<byte> vert_shadow_cast{};
    std::vector<byte> frag_shadow_cast{};
    std::vector<byte> vert_shadow_atlas{};
    std::vector<byte> frag_shadow_atlas{};
    std::vector<byte> frag_shadow_atlas_r32{};
    std::vector<byte> frag_hd2d_composite_aura{};
    std::vector<byte> frag_aura_seed_bg{};
    std::vector<byte> frag_aura_seed_actor{};
    std::vector<byte> frag_aura_field{};
    std::vector<byte> frag_aura_resolve{};
    std::vector<byte> slang_light_composite{};
    std::vector<byte> slang_shadow_map_pbr{};
};

[[nodiscard]] SceneShaderSources BuildSceneShaderSources(PresentationFilter filter);
[[nodiscard]] Opt<ExtraSceneShaderBlobs>
CompileExtraSceneShaders(const CompiledSceneShaders& base, rhi::ShaderCache& cache, StrView shader_override_dir = {},
                         Str* error_out = nullptr, core::JobSystem* jobs = nullptr);
[[nodiscard]] PipelineHandle CreateShadowCastPipeline(Device& device, const ExtraSceneShaderBlobs& extra);
[[nodiscard]] PipelineHandle CreateAuraSeedActorPipeline(Device& device, Span<const byte> vertex_spirv,
                                                         Span<const byte> fragment_spirv);
[[nodiscard]] PipelineHandle CreateShadowAtlasDepthPipeline(Device& device, const ExtraSceneShaderBlobs& extra,
                                                            TextureFormat depth_format);
[[nodiscard]] PipelineHandle CreateShadowAtlasR32Pipeline(Device& device, const ExtraSceneShaderBlobs& extra,
                                                          TextureFormat depth_format);
[[nodiscard]] PipelineHandle CreateRcComputePipeline(Device& device, Span<const byte> spirv);

} // namespace client::internal
