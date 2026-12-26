#include <engine/client/shader_library.hpp>
#include <engine/core/jobs/jobs.hpp>
#include <engine/core/profile.hpp>
#include <engine/rhi/shader_compiler.hpp>

#include "renderer_shader_sources.hpp"

#include <array>
#include <cstddef>
#include <iostream>

namespace client::detail {

using namespace rhi;

namespace {

bool CompileStage(rhi::ShaderCache& cache, StrID id, cstr filename, StrView fallback, rhi::ShaderStage stage,
                  StrView override_dir, std::vector<byte>& out_blob, Str* error_out) {
    ShaderResolveResult resolved{};
    const ShaderResolveRequest resolve_req{filename, override_dir, nullptr, fallback};
    if (!ResolveShaderSource(resolve_req, resolved, error_out)) return false;
    const rhi::ShaderCompileRequest req{id, resolved.path, resolved.source, "main", rhi::ShaderTarget::SpirV, stage};
    const auto compiled = cache.CompileOrLoad(req);
    if (!compiled) {
        if (error_out) *error_out = Str("shader ") + resolved.path + ": " + compiled.error();
        return false;
    }
    out_blob = compiled->ir_blob;
    return true;
}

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

bool CompileStageResult(rhi::ShaderCache& cache, const ShaderStageSpec& spec, StrView override_dir,
                        ShaderStageResult& out) {
    out.ok = CompileStage(cache, spec.id, spec.filename, spec.fallback, spec.stage, override_dir, out.blob, &out.error);
    return out.ok;
}

constexpr usize kSceneStageCount = 23u;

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
        {src.present_id, src.present_path, src.frag_present, rhi::ShaderStage::Fragment},
        {"scene_hd.fs"_id, "scene_hd.frag", src.frag_hd_normal, rhi::ShaderStage::Fragment},
        {"scene_hd_cutout.fs"_id, "scene_hd_cutout.frag", src.frag_hd_cutout, rhi::ShaderStage::Fragment},
        {"scene_hd_flash.fs"_id, "scene_hd_flash.frag", src.frag_hd_flash, rhi::ShaderStage::Fragment},
        {"scene_hd_flash_cutout.fs"_id, "scene_hd_flash_cutout.frag", src.frag_hd_flash_cutout,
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
        &out.frag_present,
        &out.frag_hd_normal,
        &out.frag_hd_cutout,
        &out.frag_hd_flash,
        &out.frag_hd_flash_cutout,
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

} // namespace

// Compile the shared scene vertex shader and fragment variants, applying optional file overrides.
Opt<CompiledSceneShaders> CompileSceneShaders(PresentationFilter filter, rhi::ShaderCache& cache,
                                              StrView shader_override_dir, Str* error_out, core::JobSystem* jobs) {
    ENGINE_PROFILE_ZONE_NAMED("compile_scene_shaders");
    const SceneShaderSources src = BuildSceneShaderSources(filter);
    const auto stages = BuildStageSpecs(src);
    std::array<ShaderStageResult, kSceneStageCount> results{};
    if (jobs != nullptr) {
        const Str cache_dir{cache.CacheDir()};
        jobs->ParallelFor(static_cast<u32>(stages.size()), 1u, [&](u32 start, u32 end, u32) {
            rhi::ShaderCache worker_cache(cache_dir);
            for (u32 i = start; i < end; ++i) {
                (void)CompileStageResult(worker_cache, stages[i], shader_override_dir, results[i]);
            }
        });
    } else {
        for (usize i = 0u; i < stages.size(); ++i) {
            if (!CompileStageResult(cache, stages[i], shader_override_dir, results[i])) break;
        }
    }
    for (const ShaderStageResult& res : results) {
        if (!res.ok) {
            if (error_out) {
                *error_out = res.error.empty() ? Str{"Scene shader compilation failed"} : res.error;
            }
            std::cerr << (error_out ? *error_out : Str{"Scene shader compilation failed"}) << '\n';
            return std::nullopt;
        }
    }
    return PackCompiledStages(results);
}

// Use texel coordinates so extending the atlas leaves previously built vertices intact.
PipelineHandle CreatePipeline(Device& device, const CompiledSceneShaders& shaders, TextureFormat format,
                              BlendState blend_state, bool depth_test, bool depth_write, bool solid_flash,
                              bool present_nearest) {
    const std::array<VertexAttributeDesc, 3> attributes{{
        {0, 0, VertexFormat::Float3, offsetof(Vertex, position)},
        {1, 0, VertexFormat::Float2, offsetof(Vertex, texel)},
        {2, 0, VertexFormat::Float4, offsetof(Vertex, color)},
    }};
    GraphicsPipelineDesc desc{};
    desc.vertex_spirv = shaders.vertex;
    if (present_nearest) {
        desc.fragment_spirv = shaders.frag_present;
    } else if (solid_flash) {
        desc.fragment_spirv = depth_write ? shaders.frag_flash_cutout : shaders.frag_flash;
    } else {
        desc.fragment_spirv = depth_write ? shaders.frag_cutout : shaders.frag_normal;
    }
    desc.vertex_stride = sizeof(Vertex);
    desc.vertex_attributes = attributes;
    desc.color_format = format;
    desc.enable_blend = true;
    desc.blend_state = blend_state;
    desc.num_fragment_samplers = 1;
    desc.enable_depth_test = depth_test;
    desc.enable_depth_write = depth_write;
    desc.has_depth_target = true;
    desc.depth_format = TextureFormat::D32Float;
    switch (blend_state) {
    case BlendState::Alpha:
        desc.debug_name = present_nearest ? "scene_present" : "scene_alpha";
        break;
    case BlendState::Additive:
    case BlendState::QuarterAdditive:
        desc.debug_name = "scene_additive";
        break;
    case BlendState::Subtractive:
        desc.debug_name = "scene_subtractive";
        break;
    }
    return device.CreateGraphicsPipeline(desc);
}

PipelineHandle CreatePresentTargetPipeline(Device& device, const CompiledSceneShaders& shaders, TextureFormat format) {
    const std::array<VertexAttributeDesc, 3> attributes{{
        {0, 0, VertexFormat::Float3, offsetof(Vertex, position)},
        {1, 0, VertexFormat::Float2, offsetof(Vertex, texel)},
        {2, 0, VertexFormat::Float4, offsetof(Vertex, color)},
    }};
    GraphicsPipelineDesc desc{};
    desc.vertex_spirv = shaders.vertex;
    desc.fragment_spirv = shaders.frag_present;
    desc.vertex_stride = sizeof(Vertex);
    desc.vertex_attributes = attributes;
    desc.color_format = format;
    desc.enable_blend = false;
    desc.num_fragment_samplers = 1u;
    desc.enable_depth_test = false;
    desc.enable_depth_write = false;
    desc.has_depth_target = false;
    desc.debug_name = "scene_present_target";
    return device.CreateGraphicsPipeline(desc);
}

PipelineHandle CreateHdPipeline(Device& device, const CompiledSceneShaders& shaders, TextureFormat format,
                                BlendState blend_state, bool depth_test, bool depth_write, bool solid_flash) {
    const std::array<VertexAttributeDesc, 3> attributes{{
        {0, 0, VertexFormat::Float3, offsetof(Vertex, position)},
        {1, 0, VertexFormat::Float2, offsetof(Vertex, texel)},
        {2, 0, VertexFormat::Float4, offsetof(Vertex, color)},
    }};
    GraphicsPipelineDesc desc{};
    desc.vertex_spirv = shaders.vertex;
    if (solid_flash) {
        desc.fragment_spirv = depth_write ? shaders.frag_hd_flash_cutout : shaders.frag_hd_flash;
    } else {
        desc.fragment_spirv = depth_write ? shaders.frag_hd_cutout : shaders.frag_hd_normal;
    }
    desc.vertex_stride = sizeof(Vertex);
    desc.vertex_attributes = attributes;
    desc.color_format = format;
    desc.enable_blend = true;
    desc.blend_state = blend_state;
    desc.num_fragment_samplers = 2u;
    desc.num_fragment_uniform_buffers = 1u;
    desc.enable_depth_test = depth_test;
    desc.enable_depth_write = depth_write;
    desc.has_depth_target = true;
    desc.depth_format = TextureFormat::D32Float;
    desc.debug_name = "scene_hd";
    return device.CreateGraphicsPipeline(desc);
}

PipelineHandle CreateWorldPipeline(Device& device, const WorldShaderBlobs& shaders, TextureFormat format,
                                   BlendState blend_state, bool depth_test, bool depth_write, bool solid_flash,
                                   bool hdr) {
    const std::array<VertexAttributeDesc, 3> attributes{{
        {0, 0, VertexFormat::Float3, offsetof(Vertex, position)},
        {1, 0, VertexFormat::Float2, offsetof(Vertex, texel)},
        {2, 0, VertexFormat::Float4, offsetof(Vertex, color)},
    }};
    GraphicsPipelineDesc desc{};
    desc.vertex_spirv = shaders.vertex;
    if (hdr) {
        if (solid_flash) {
            desc.fragment_spirv = depth_write ? shaders.frag_hd_flash_cutout : shaders.frag_hd_flash;
        } else {
            desc.fragment_spirv = depth_write ? shaders.frag_hd_cutout : shaders.frag_hd_normal;
        }
        desc.num_fragment_samplers = 2u;
        desc.num_fragment_uniform_buffers = 1u;
        desc.debug_name = "scene_world_hd";
    } else {
        if (solid_flash) {
            desc.fragment_spirv = depth_write ? shaders.frag_flash_cutout : shaders.frag_flash;
        } else {
            desc.fragment_spirv = depth_write ? shaders.frag_cutout : shaders.frag_normal;
        }
        desc.num_fragment_samplers = 1u;
        desc.debug_name = "scene_world";
    }
    desc.num_vertex_uniform_buffers = 1u;
    desc.vertex_stride = sizeof(Vertex);
    desc.vertex_attributes = attributes;
    desc.color_format = format;
    desc.enable_blend = true;
    desc.blend_state = blend_state;
    desc.enable_depth_test = depth_test;
    desc.enable_depth_write = depth_write;
    desc.has_depth_target = true;
    desc.depth_format = TextureFormat::D32Float;
    return device.CreateGraphicsPipeline(desc);
}

PipelineHandle CreateFullscreenPostPipeline(Device& device, Span<const byte> vertex_spirv,
                                            Span<const byte> fragment_spirv, TextureFormat format, u32 num_samplers,
                                            u32 num_fragment_uniforms, cstr debug_name) {
    GraphicsPipelineDesc desc{};
    desc.vertex_spirv = vertex_spirv;
    desc.fragment_spirv = fragment_spirv;
    desc.vertex_stride = 0u;
    desc.color_format = format;
    desc.enable_blend = false;
    desc.num_fragment_samplers = num_samplers;
    desc.num_fragment_uniform_buffers = num_fragment_uniforms;
    desc.enable_depth_test = false;
    desc.enable_depth_write = false;
    desc.has_depth_target = false;
    desc.debug_name = debug_name;
    return device.CreateGraphicsPipeline(desc);
}

} // namespace client::detail
