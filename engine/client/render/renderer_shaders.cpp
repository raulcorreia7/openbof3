#include <engine/client/render/shader_library.hpp>
#include <engine/core/jobs/jobs.hpp>
#include <engine/core/log/log.hpp>
#include <engine/core/profile.hpp>
#include <engine/rhi/shader_compiler.hpp>

#include "renderer_shader_sources.hpp"

#include <algorithm>
#include <array>
#include <cstddef>

namespace client::internal {

using namespace rhi;

namespace {

constexpr std::array<VertexAttributeDesc, 4> kSceneVertexAttributes{{
    {0, 0, VertexFormat::Float3, offsetof(Vertex, position)},
    {1, 0, VertexFormat::Float2, offsetof(Vertex, texel)},
    {2, 0, VertexFormat::Float4, offsetof(Vertex, color)},
    {3, 0, VertexFormat::Float3, offsetof(Vertex, normal)},
}};

struct ShaderStageSpec {
    StrID id{};
    cstr filename = nullptr;
    StrView fallback{};
    rhi::ShaderStage stage = rhi::ShaderStage::Fragment;
};

struct ShaderStageResult {
    std::vector<byte> blob;
    Str error;
    bool ok = false;
};

bool CompileStage(rhi::ShaderCache& cache, const ShaderStageSpec& spec, StrView override_dir, ShaderStageResult& out) {
    ShaderResolveResult resolved{};
    const ShaderResolveRequest resolve_req{spec.filename, override_dir, nullptr, spec.fallback};
    if (!ResolveShaderSource(resolve_req, resolved, &out.error)) {
        out.ok = false;
        return false;
    }
    const rhi::ShaderCompileRequest req{spec.id,   resolved.path, resolved.source, "main", rhi::ShaderTarget::SpirV,
                                        spec.stage};
    const auto compiled = cache.CompileOrLoad(req);
    if (!compiled) {
        out.error = Str("shader ") + resolved.path + ": " + compiled.error();
        out.ok = false;
        return false;
    }
    out.blob = compiled->ir_blob;
    out.ok = true;
    return true;
}

constexpr usize kSceneStageCount = 27u;

std::array<ShaderStageSpec, kSceneStageCount> BuildStageSpecs(const SceneShaderSources& src) noexcept {
    return {{
        {"scene.vs"_id, "scene.vert", src.vertex, rhi::ShaderStage::Vertex},
        {"scene_world.vs"_id, "scene_world.vert", src.world_vertex, rhi::ShaderStage::Vertex},
        {"scene_world.fs"_id, "scene_world.frag", src.world_frag_normal, rhi::ShaderStage::Fragment},
        {"scene_world_cutout.fs"_id, "scene_world_cutout.frag", src.world_frag_cutout, rhi::ShaderStage::Fragment},
        {"scene_world_flash.fs"_id, "scene_world_flash.frag", src.world_frag_flash, rhi::ShaderStage::Fragment},
        {"scene_world_flash_cutout.fs"_id, "scene_world_flash_cutout.frag", src.world_frag_flash_cutout,
         rhi::ShaderStage::Fragment},
        {"scene_world_hd.fs"_id, "scene_world_hd.frag", src.world_frag_hd_normal, rhi::ShaderStage::Fragment},
        {"scene_world_hd_cutout.fs"_id, "scene_world_hd_cutout.frag", src.world_frag_hd_cutout,
         rhi::ShaderStage::Fragment},
        {"scene_world_hd_flash.fs"_id, "scene_world_hd_flash.frag", src.world_frag_hd_flash,
         rhi::ShaderStage::Fragment},
        {"scene_world_hd_flash_cutout.fs"_id, "scene_world_hd_flash_cutout.frag", src.world_frag_hd_flash_cutout,
         rhi::ShaderStage::Fragment},
        {"scene.fs"_id, "scene.frag", src.frag_normal, rhi::ShaderStage::Fragment},
        {"scene_cutout.fs"_id, "scene_cutout.frag", src.frag_cutout, rhi::ShaderStage::Fragment},
        {"scene_flash.fs"_id, "scene_flash.frag", src.frag_flash, rhi::ShaderStage::Fragment},
        {"scene_flash_cutout.fs"_id, "scene_flash_cutout.frag", src.frag_flash_cutout, rhi::ShaderStage::Fragment},
        {"scene_mask.fs"_id, "scene_mask.frag", src.frag_mask, rhi::ShaderStage::Fragment},
        {"scene_mask_cutout.fs"_id, "scene_mask_cutout.frag", src.frag_mask_cutout, rhi::ShaderStage::Fragment},
        {src.present_id, src.present_path, src.frag_present, rhi::ShaderStage::Fragment},
        {"scene_hd.fs"_id, "scene_hd.frag", src.frag_hd_normal, rhi::ShaderStage::Fragment},
        {"scene_hd_cutout.fs"_id, "scene_hd_cutout.frag", src.frag_hd_cutout, rhi::ShaderStage::Fragment},
        {"scene_hd_flash.fs"_id, "scene_hd_flash.frag", src.frag_hd_flash, rhi::ShaderStage::Fragment},
        {"scene_hd_flash_cutout.fs"_id, "scene_hd_flash_cutout.frag", src.frag_hd_flash_cutout,
         rhi::ShaderStage::Fragment},
        {"scene_hd_mask.fs"_id, "scene_hd_mask.frag", src.frag_hd_mask, rhi::ShaderStage::Fragment},
        {"scene_hd_mask_cutout.fs"_id, "scene_hd_mask_cutout.frag", src.frag_hd_mask_cutout,
         rhi::ShaderStage::Fragment},
        {"fullscreen.vs"_id, "fullscreen.vert", src.fullscreen_vert, rhi::ShaderStage::Vertex},
        {"hd2d_bloom_extract.fs"_id, "hd2d_bloom_extract.frag", src.frag_bloom_extract, rhi::ShaderStage::Fragment},
        {"hd2d_bloom_blur.fs"_id, "hd2d_bloom_blur.frag", src.frag_bloom_blur, rhi::ShaderStage::Fragment},
        {"hd2d_composite.fs"_id, "hd2d_composite.frag", src.frag_hd2d_composite, rhi::ShaderStage::Fragment},
    }};
}

CompiledSceneShaders PackCompiledStages(std::array<ShaderStageResult, kSceneStageCount>& results) noexcept {
    CompiledSceneShaders out{};
    std::array<std::vector<byte>*, kSceneStageCount> dsts{{
        &out.vertex,
        &out.world_vertex,
        &out.world_frag_normal,
        &out.world_frag_cutout,
        &out.world_frag_flash,
        &out.world_frag_flash_cutout,
        &out.world_frag_hd_normal,
        &out.world_frag_hd_cutout,
        &out.world_frag_hd_flash,
        &out.world_frag_hd_flash_cutout,
        &out.frag_normal,
        &out.frag_cutout,
        &out.frag_flash,
        &out.frag_flash_cutout,
        &out.frag_mask,
        &out.frag_mask_cutout,
        &out.frag_present,
        &out.frag_hd_normal,
        &out.frag_hd_cutout,
        &out.frag_hd_flash,
        &out.frag_hd_flash_cutout,
        &out.frag_hd_mask,
        &out.frag_hd_mask_cutout,
        &out.fullscreen_vert,
        &out.frag_bloom_extract,
        &out.frag_bloom_blur,
        &out.frag_hd2d_composite,
    }};
    for (usize i = 0u; i < kSceneStageCount; ++i) {
        *dsts[i] = std::move(results[i].blob);
    }
    return out;
}

[[nodiscard]] cstr SceneBlendDebugName(BlendState blend_state, bool present_nearest) noexcept {
    if (present_nearest) return "scene_present";
    switch (blend_state) {
    case BlendState::Alpha:
        return "scene_alpha";
    case BlendState::PremultipliedAlpha:
        return "scene_premul";
    case BlendState::Additive:
    case BlendState::QuarterAdditive:
        return "scene_additive";
    case BlendState::Subtractive:
        return "scene_subtractive";
    }
    return "scene_alpha";
}

[[nodiscard]] std::array<ColorTargetDesc, 2> MakeHdrColorTargets(TextureFormat hdr_format, BlendState blend_state,
                                                                 bool force_preserve_receiver = false) noexcept {
    // Target 1 (scene_receiver, RGBA16Float) uses Additive blend (src.a * src.rgb + dst.rgb, dst.a) when
    // preserving the underlying receiver; non-actor draws output actor_mask = src.a = 0, leaving depth/flags untouched.
    const bool preserve_receiver = force_preserve_receiver || blend_state != BlendState::Alpha;
    return {{
        ColorTargetDesc{hdr_format, true, blend_state},
        ColorTargetDesc{TextureFormat::RGBA16Float, preserve_receiver, BlendState::Additive},
    }};
}

bool CompileStageTable(Span<const ShaderStageSpec> stages, std::span<ShaderStageResult> results,
                       rhi::ShaderCache& cache, StrView shader_override_dir, StrView fallback_error, Str* error_out,
                       core::JobSystem* jobs) {
    if (jobs != nullptr) {
        const Str cache_dir{cache.CacheDir()};
        jobs->ParallelFor(static_cast<u32>(stages.size()), 1u, [&](u32 start, u32 end, u32) {
            rhi::ShaderCache worker_cache(cache_dir);
            for (u32 i = start; i < end; ++i) {
                (void)CompileStage(worker_cache, stages[i], shader_override_dir, results[i]);
            }
        });
    } else {
        for (usize i = 0u; i < stages.size(); ++i) {
            if (!CompileStage(cache, stages[i], shader_override_dir, results[i])) break;
        }
    }
    const auto failed = std::ranges::find_if(results, [](const ShaderStageResult& res) { return !res.ok; });
    if (failed != results.end()) {
        if (error_out) {
            *error_out = failed->error.empty() ? Str{fallback_error} : failed->error;
        }
        ENGINE_LOG_WARN("renderer", error_out ? StrView{*error_out} : fallback_error);
        return false;
    }
    return true;
}

} // namespace

Opt<CompiledSceneShaders> CompileSceneShaders(PresentationFilter filter, rhi::ShaderCache& cache,
                                              StrView shader_override_dir, Str* error_out, core::JobSystem* jobs) {
    ENGINE_PROFILE_ZONE_NAMED("compile_scene_shaders");
    const SceneShaderSources src = BuildSceneShaderSources(filter);
    const auto stages = BuildStageSpecs(src);
    std::array<ShaderStageResult, kSceneStageCount> results{};
    if (!CompileStageTable(stages, results, cache, shader_override_dir, "Scene shader compilation failed", error_out,
                           jobs)) {
        return std::nullopt;
    }
    return PackCompiledStages(results);
}

PipelineHandle CreatePipeline(Device& device, const CompiledSceneShaders& shaders, const PipelineCreateDesc& cfg) {
    GraphicsPipelineDesc desc{};
    desc.vertex_spirv = shaders.vertex;
    if (cfg.present_nearest) {
        desc.fragment_spirv = shaders.frag_present;
    } else if (cfg.solid_flash) {
        desc.fragment_spirv = cfg.depth_write ? shaders.frag_flash_cutout : shaders.frag_flash;
    } else {
        desc.fragment_spirv = cfg.depth_write ? shaders.frag_cutout : shaders.frag_normal;
    }
    desc.vertex_stride = sizeof(Vertex);
    desc.vertex_attributes = kSceneVertexAttributes;
    desc.color_format = cfg.color_format;
    desc.enable_blend = true;
    desc.blend_state = cfg.blend_state;
    desc.num_fragment_samplers = 1;
    desc.enable_depth_test = cfg.depth_test;
    desc.enable_depth_write = cfg.depth_write;
    desc.has_depth_target = true;
    desc.depth_format = cfg.depth_format;
    desc.debug_name = SceneBlendDebugName(cfg.blend_state, cfg.present_nearest);
    return device.CreateGraphicsPipeline(desc);
}

PipelineHandle CreateUiPipeline(Device& device, const CompiledSceneShaders& shaders, const PipelineCreateDesc& cfg) {
    GraphicsPipelineDesc desc{};
    desc.vertex_spirv = shaders.vertex;
    if (cfg.alpha_mask) {
        desc.fragment_spirv = shaders.frag_mask;
    } else {
        desc.fragment_spirv = cfg.solid_flash ? shaders.frag_flash : shaders.frag_normal;
    }
    desc.vertex_stride = sizeof(Vertex);
    desc.vertex_attributes = kSceneVertexAttributes;
    desc.color_format = cfg.color_format;
    desc.enable_blend = true;
    desc.blend_state = cfg.blend_state;
    desc.num_fragment_samplers = 1u;
    desc.enable_depth_test = false;
    desc.enable_depth_write = false;
    desc.has_depth_target = false;
    desc.debug_name = cfg.alpha_mask ? "ui_overlay_mask" : "ui_overlay";
    return device.CreateGraphicsPipeline(desc);
}

PipelineHandle CreateMaskPipeline(Device& device, const MaskShaderBlobs& shaders, const PipelineCreateDesc& cfg) {
    GraphicsPipelineDesc desc{};
    const auto hdr_targets = MakeHdrColorTargets(cfg.color_format, cfg.blend_state);
    desc.vertex_spirv = shaders.vertex;
    if (cfg.hdr) {
        desc.fragment_spirv = cfg.depth_write ? shaders.frag_hd_mask_cutout : shaders.frag_hd_mask;
        desc.num_fragment_samplers = 5u;
        desc.num_fragment_uniform_buffers = 1u;
        desc.color_targets = hdr_targets;
        desc.debug_name = "scene_hd_mask";
    } else {
        desc.fragment_spirv = cfg.depth_write ? shaders.frag_mask_cutout : shaders.frag_mask;
        desc.num_fragment_samplers = 1u;
        desc.debug_name = "scene_mask";
    }
    desc.vertex_stride = sizeof(Vertex);
    desc.vertex_attributes = kSceneVertexAttributes;
    desc.color_format = cfg.color_format;
    desc.enable_blend = true;
    desc.blend_state = cfg.blend_state;
    desc.enable_depth_test = cfg.depth_test;
    desc.enable_depth_write = cfg.depth_write;
    desc.has_depth_target = true;
    desc.depth_format = cfg.depth_format;
    return device.CreateGraphicsPipeline(desc);
}

PipelineHandle CreatePresentTargetPipeline(Device& device, const CompiledSceneShaders& shaders, TextureFormat format) {
    GraphicsPipelineDesc desc{};
    desc.vertex_spirv = shaders.vertex;
    desc.fragment_spirv = shaders.frag_present;
    desc.vertex_stride = sizeof(Vertex);
    desc.vertex_attributes = kSceneVertexAttributes;
    desc.color_format = format;
    desc.enable_blend = false;
    desc.num_fragment_samplers = 1u;
    desc.enable_depth_test = false;
    desc.enable_depth_write = false;
    desc.has_depth_target = false;
    desc.debug_name = "scene_present_target";
    return device.CreateGraphicsPipeline(desc);
}

PipelineHandle CreateHdPipeline(Device& device, const CompiledSceneShaders& shaders, const PipelineCreateDesc& cfg) {
    GraphicsPipelineDesc desc{};
    const auto hdr_targets = MakeHdrColorTargets(cfg.color_format, cfg.blend_state);
    desc.vertex_spirv = shaders.vertex;
    if (cfg.solid_flash) {
        desc.fragment_spirv = cfg.depth_write ? shaders.frag_hd_flash_cutout : shaders.frag_hd_flash;
    } else {
        desc.fragment_spirv = cfg.depth_write ? shaders.frag_hd_cutout : shaders.frag_hd_normal;
    }
    desc.vertex_stride = sizeof(Vertex);
    desc.vertex_attributes = kSceneVertexAttributes;
    desc.color_format = cfg.color_format;
    desc.color_targets = hdr_targets;
    desc.enable_blend = true;
    desc.blend_state = cfg.blend_state;
    desc.num_fragment_samplers = 5u;
    desc.num_fragment_uniform_buffers = 1u;
    desc.enable_depth_test = cfg.depth_test;
    desc.enable_depth_write = cfg.depth_write;
    desc.has_depth_target = true;
    desc.depth_format = cfg.depth_format;
    desc.debug_name = "scene_hd";
    return device.CreateGraphicsPipeline(desc);
}

PipelineHandle CreateWorldPipeline(Device& device, const WorldShaderBlobs& shaders, const PipelineCreateDesc& cfg) {
    GraphicsPipelineDesc desc{};
    const auto hdr_targets = MakeHdrColorTargets(cfg.color_format, cfg.blend_state);
    desc.vertex_spirv = shaders.vertex;
    if (cfg.hdr) {
        if (cfg.solid_flash) {
            desc.fragment_spirv = cfg.depth_write ? shaders.frag_hd_flash_cutout : shaders.frag_hd_flash;
        } else {
            desc.fragment_spirv = cfg.depth_write ? shaders.frag_hd_cutout : shaders.frag_hd_normal;
        }
        desc.num_fragment_samplers = 5u;
        desc.num_fragment_uniform_buffers = 1u;
        desc.color_targets = hdr_targets;
        desc.debug_name = "scene_world_hd";
    } else {
        if (cfg.solid_flash) {
            desc.fragment_spirv = cfg.depth_write ? shaders.frag_flash_cutout : shaders.frag_flash;
        } else {
            desc.fragment_spirv = cfg.depth_write ? shaders.frag_cutout : shaders.frag_normal;
        }
        desc.num_fragment_samplers = 1u;
        desc.debug_name = "scene_world";
    }
    desc.num_vertex_uniform_buffers = 1u;
    desc.vertex_stride = sizeof(Vertex);
    desc.vertex_attributes = kSceneVertexAttributes;
    desc.color_format = cfg.color_format;
    desc.enable_blend = true;
    desc.blend_state = cfg.blend_state;
    desc.enable_depth_test = cfg.depth_test;
    desc.enable_depth_write = cfg.depth_write;
    desc.has_depth_target = true;
    desc.depth_format = cfg.depth_format;
    return device.CreateGraphicsPipeline(desc);
}

PipelineHandle CreateReceiverPreservingHdrPipeline(Device& device, Span<const byte> vertex_spirv,
                                                   Span<const byte> fragment_spirv, TextureFormat hdr_format,
                                                   TextureFormat depth_format, BlendState blend_state, bool depth_test,
                                                   bool depth_write, cstr debug_name) {
    if (vertex_spirv.empty() || fragment_spirv.empty()) return {};
    GraphicsPipelineDesc desc{};
    const auto hdr_targets = MakeHdrColorTargets(hdr_format, blend_state, true);
    desc.vertex_spirv = vertex_spirv;
    desc.fragment_spirv = fragment_spirv;
    desc.vertex_stride = sizeof(Vertex);
    desc.vertex_attributes = kSceneVertexAttributes;
    desc.color_format = hdr_format;
    desc.color_targets = hdr_targets;
    desc.enable_blend = true;
    desc.blend_state = blend_state;
    desc.num_fragment_samplers = 5u;
    desc.num_fragment_uniform_buffers = 1u;
    desc.enable_depth_test = depth_test;
    desc.enable_depth_write = depth_write;
    desc.has_depth_target = true;
    desc.depth_format = depth_format;
    desc.debug_name = debug_name != nullptr ? debug_name : "scene_hd_preserve_receiver";
    return device.CreateGraphicsPipeline(desc);
}

PipelineHandle CreateShadowCastPipeline(Device& device, const ExtraSceneShaderBlobs& extra) {
    GraphicsPipelineDesc desc{};
    desc.vertex_spirv = extra.vert_shadow_cast;
    desc.fragment_spirv = extra.frag_shadow_cast;
    desc.vertex_stride = sizeof(Vertex);
    constexpr usize kPositionUvColor = 3u;
    desc.vertex_attributes = Span{kSceneVertexAttributes}.first<kPositionUvColor>();
    desc.color_format = TextureFormat::RGBA8Unorm;
    desc.enable_blend = true;
    desc.blend_state = BlendState::Alpha;
    desc.num_fragment_samplers = 2u;
    desc.num_vertex_uniform_buffers = 1u;
    desc.debug_name = "shadow_cast";
    return device.CreateGraphicsPipeline(desc);
}

PipelineHandle CreateFullscreenPostPipeline(Device& device, const FullscreenPostPipelineDesc& cfg) {
    constexpr u32 kBloomExtractSamplers = 2u;
    constexpr u32 kCompositeSamplers = 3u;
    u32 sampler_count = cfg.num_samplers;
    const StrView name = cfg.debug_name != nullptr ? StrView{cfg.debug_name} : StrView{};
    if (name == "hd2d_bloom_extract") {
        sampler_count = std::max(sampler_count, kBloomExtractSamplers);
    } else if (name == "hd2d_composite") {
        sampler_count = std::max(sampler_count, kCompositeSamplers);
    }
    GraphicsPipelineDesc desc{};
    desc.vertex_spirv = cfg.vertex_spirv;
    desc.fragment_spirv = cfg.fragment_spirv;
    desc.vertex_stride = 0u;
    desc.color_format = cfg.format;
    desc.enable_blend = false;
    desc.num_fragment_samplers = sampler_count;
    desc.num_fragment_uniform_buffers = cfg.num_fragment_uniforms;
    desc.enable_depth_test = false;
    desc.enable_depth_write = false;
    desc.has_depth_target = false;
    desc.debug_name = cfg.debug_name;
    return device.CreateGraphicsPipeline(desc);
}

Opt<ExtraSceneShaderBlobs> CompileExtraSceneShaders(const CompiledSceneShaders& base, rhi::ShaderCache& cache,
                                                    StrView shader_override_dir, Str* error_out,
                                                    core::JobSystem* jobs) {
    ENGINE_PROFILE_ZONE_NAMED("compile_extra_scene_shaders");
    const SceneShaderSources src = BuildSceneShaderSources(PresentationFilter::Nearest);
    constexpr usize kExtraStageCount = 5u;
    const std::array<ShaderStageSpec, kExtraStageCount> stages{{
        {"scene_world_precise.vs"_id, "scene_world_precise.vert", src.world_vertex_precise, rhi::ShaderStage::Vertex},
        {"light_rc.cs"_id, "light_rc.comp", src.comp_light_rc, rhi::ShaderStage::Compute},
        {"light_ao_shadow.fs"_id, "light_ao_shadow.frag", src.frag_light_ao_shadow, rhi::ShaderStage::Fragment},
        {"shadow_cast.vs"_id, "shadow_cast.vert", src.vert_shadow_cast, rhi::ShaderStage::Vertex},
        {"shadow_cast.fs"_id, "shadow_cast.frag", src.frag_shadow_cast, rhi::ShaderStage::Fragment},
    }};
    std::array<ShaderStageResult, kExtraStageCount> results{};
    if (!CompileStageTable(stages, results, cache, shader_override_dir, "Extra scene shader compilation failed",
                           error_out, jobs)) {
        return std::nullopt;
    }
    ExtraSceneShaderBlobs out{};
    out.world_precise = WorldShaderBlobs{
        std::move(results[0].blob), base.frag_normal,    base.frag_cutout,    base.frag_flash,
        base.frag_flash_cutout,     base.frag_hd_normal, base.frag_hd_cutout, base.frag_hd_flash,
        base.frag_hd_flash_cutout,
    };
    out.comp_light_rc = std::move(results[1].blob);
    out.frag_light_ao_shadow = std::move(results[2].blob);
    constexpr usize kCastVertex = 3u;
    constexpr usize kCastFragment = 4u;
    out.vert_shadow_cast = std::move(results[kCastVertex].blob);
    out.frag_shadow_cast = std::move(results[kCastFragment].blob);
    return out;
}

PipelineHandle CreateRcComputePipeline(Device& device, Span<const byte> spirv) {
    ComputePipelineDesc desc{};
    desc.spirv = spirv;
    desc.entry = "main";
    desc.num_samplers = 2u;
    desc.num_readwrite_storage_textures = 2u;
    desc.num_uniform_buffers = 1u;
    constexpr u32 kRcWorkgroupSize = 8u;
    desc.threadcount_x = kRcWorkgroupSize;
    desc.threadcount_y = kRcWorkgroupSize;
    desc.threadcount_z = 1u;
    desc.debug_name = "light_rc";
    return device.CreateComputePipeline(desc);
}

} // namespace client::internal
