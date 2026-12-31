#include <engine/client/render/shader_library.hpp>
#include <engine/core/jobs/jobs.hpp>
#include <engine/core/log/log.hpp>
#include <engine/core/profile.hpp>
#include <engine/core/utf8.hpp>
#include <engine/platform/fs/files.hpp>
#include <engine/rhi/shader_compiler.hpp>

#include "renderer_shader_sources.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <filesystem>
#include <stdexcept>
#include <vector>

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
    rhi::ShaderCompileRequest req{spec.id,   resolved.path, resolved.source, "main", rhi::ShaderTarget::SpirV,
                                  spec.stage};
    if (resolved.path.ends_with(".slang")) {
        req.language = rhi::ShaderLanguage::Slang;
        const std::filesystem::path p = core::PathFromUtf8(resolved.path);
        req.include_dir = core::PathToUtf8(p.parent_path());
        std::filesystem::path spv = p;
        spv.replace_extension(".spv");
        req.spv_fallback_path = core::PathToUtf8(spv);
    }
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

struct SlangOverrideSpec {
    Str filename;
    rhi::ShaderStage stage = rhi::ShaderStage::Fragment;
    Str entry = "main";
};

[[nodiscard]] bool ClassifySlangEntrypoint(StrView filename, SlangOverrideSpec& out) {
    if (filename.ends_with(".vert.slang")) {
        out = {Str{filename}, rhi::ShaderStage::Vertex, "main"};
        return true;
    }
    if (filename.ends_with(".frag.slang")) {
        out = {Str{filename}, rhi::ShaderStage::Fragment, "main"};
        return true;
    }
    if (filename.ends_with(".comp.slang")) {
        out = {Str{filename}, rhi::ShaderStage::Compute, "main"};
        return true;
    }
    if (filename == "shadow_map_pbr.slang") {
        out = {Str{filename}, rhi::ShaderStage::Fragment, "shadowMapPbrMain"};
        return true;
    }
    return false;
}

bool CompileSlangDirOverrides(rhi::ShaderCache& cache, StrView override_dir, ExtraSceneShaderBlobs& out,
                              Str* error_out) {
    if (override_dir.empty()) return true;
    namespace fs = std::filesystem;
    const fs::path root = core::PathFromUtf8(override_dir);
    std::vector<fs::path> scan_dirs;
    std::error_code ec;
    if (fs::is_directory(root, ec) && !ec) scan_dirs.push_back(root);
    const fs::path sub = root / "slang";
    if (fs::is_directory(sub, ec) && !ec) scan_dirs.push_back(sub);

    for (const fs::path& dir : scan_dirs) {
        std::vector<fs::path> files;
        for (const auto& entry : fs::directory_iterator(dir, ec)) {
            if (ec) break;
            if (entry.is_regular_file(ec) && !ec) files.push_back(entry.path());
        }
        std::ranges::sort(files);
        for (const fs::path& file : files) {
            const Str name = core::PathToUtf8(file.filename());
            SlangOverrideSpec spec{};
            if (!ClassifySlangEntrypoint(name, spec)) continue;
            Str source;
            try {
                source = platform::ReadFile(file, kMaxShaderOverrideBytes);
            } catch (const std::exception& e) {
                if (error_out) *error_out = Str("slang override read failed for ") + name + ": " + e.what();
                return false;
            }
            fs::path spv_path = file;
            spv_path.replace_extension(".spv");
            const rhi::ShaderCompileRequest req{
                .shader_id = StrID{name},
                .source_path = core::PathToUtf8(file),
                .source_code = std::move(source),
                .entry_point = spec.entry,
                .target = rhi::ShaderTarget::SpirV,
                .stage = spec.stage,
                .language = rhi::ShaderLanguage::Slang,
                .include_dir = core::PathToUtf8(dir),
                .spv_fallback_path = core::PathToUtf8(spv_path),
            };
            const auto compiled = cache.CompileOrLoad(req);
            if (!compiled) {
                if (error_out) *error_out = Str("slang shader ") + req.source_path + ": " + compiled.error();
                ENGINE_LOG_WARN("renderer", error_out ? StrView{*error_out} : StrView{"Slang hot-reload failed"});
                return false;
            }
            if (name == "light_composite.frag.slang") {
                out.slang_light_composite = compiled->ir_blob;
            } else if (name == "shadow_map_pbr.slang") {
                out.slang_shadow_map_pbr = compiled->ir_blob;
            } else if (name == "aura_field.frag.slang") {
                out.frag_aura_field = compiled->ir_blob;
            } else if (name == "aura_resolve.frag.slang") {
                out.frag_aura_resolve = compiled->ir_blob;
            }
        }
    }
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

PipelineHandle CreateDepthlessSceneTargetPipeline(Device& device, Span<const byte> vertex_spirv,
                                                  Span<const byte> fragment_spirv, TextureFormat format,
                                                  u32 num_samplers, u32 num_uniforms, const char* debug_name) {
    if (vertex_spirv.empty() || fragment_spirv.empty()) return {};
    return device.CreateGraphicsPipeline(GraphicsPipelineDesc{
        .vertex_spirv = vertex_spirv,
        .fragment_spirv = fragment_spirv,
        .vertex_stride = sizeof(Vertex),
        .vertex_attributes = kSceneVertexAttributes,
        .color_format = format,
        .enable_blend = false,
        .num_fragment_samplers = num_samplers,
        .num_fragment_uniform_buffers = num_uniforms,
        .debug_name = debug_name,
    });
}

PipelineHandle CreatePresentTargetPipeline(Device& device, const CompiledSceneShaders& shaders, TextureFormat format) {
    return CreateDepthlessSceneTargetPipeline(device, shaders.vertex, shaders.frag_present, format, 1u, 0u,
                                              "scene_present_target");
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
    constexpr usize kPositionUvColor = 3u;
    return device.CreateGraphicsPipeline({
        .vertex_spirv = extra.vert_shadow_cast,
        .fragment_spirv = extra.frag_shadow_cast,
        .vertex_stride = sizeof(Vertex),
        .vertex_attributes = Span{kSceneVertexAttributes}.first<kPositionUvColor>(),
        .color_format = TextureFormat::RGBA8Unorm,
        .enable_blend = true,
        .num_fragment_samplers = 2u,
        .num_vertex_uniform_buffers = 1u,
        .debug_name = "shadow_cast",
        .blend_state = BlendState::Alpha,
    });
}

PipelineHandle CreateAuraSeedActorPipeline(Device& device, Span<const byte> vertex_spirv,
                                           Span<const byte> fragment_spirv) {
    return CreateDepthlessSceneTargetPipeline(device, vertex_spirv, fragment_spirv, TextureFormat::RGBA16Float, 2u, 1u,
                                              "aura_seed_actor");
}

PipelineHandle CreateShadowAtlasDepthPipeline(Device& device, const ExtraSceneShaderBlobs& extra,
                                              TextureFormat depth_format) {
    if (extra.vert_shadow_atlas.empty() || extra.frag_shadow_atlas.empty()) return {};
    constexpr usize kPositionUvColor = 3u;
    GraphicsPipelineDesc desc{};
    desc.vertex_spirv = extra.vert_shadow_atlas;
    desc.fragment_spirv = extra.frag_shadow_atlas;
    desc.vertex_stride = sizeof(Vertex);
    desc.vertex_attributes = Span{kSceneVertexAttributes}.first<kPositionUvColor>();
    desc.num_fragment_samplers = 1u;
    desc.num_vertex_uniform_buffers = 1u;
    desc.enable_depth_test = true;
    desc.enable_depth_write = true;
    desc.has_depth_target = true;
    desc.depth_format = depth_format;
    desc.depth_only = true;
    desc.debug_name = "shadow_atlas_depth";
    return device.CreateGraphicsPipeline(desc);
}

PipelineHandle CreateShadowAtlasR32Pipeline(Device& device, const ExtraSceneShaderBlobs& extra,
                                            TextureFormat depth_format) {
    if (extra.vert_shadow_atlas.empty() || extra.frag_shadow_atlas_r32.empty()) return {};
    constexpr usize kPositionUvColor = 3u;
    GraphicsPipelineDesc desc{};
    desc.vertex_spirv = extra.vert_shadow_atlas;
    desc.fragment_spirv = extra.frag_shadow_atlas_r32;
    desc.vertex_stride = sizeof(Vertex);
    desc.vertex_attributes = Span{kSceneVertexAttributes}.first<kPositionUvColor>();
    desc.color_format = TextureFormat::R32Float;
    desc.enable_blend = false;
    desc.num_fragment_samplers = 1u;
    desc.num_vertex_uniform_buffers = 1u;
    desc.enable_depth_test = true;
    desc.enable_depth_write = true;
    desc.has_depth_target = true;
    desc.depth_format = depth_format;
    desc.debug_name = "shadow_atlas_r32";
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
    constexpr usize kExtraStageCount = 13u;
    const std::array<ShaderStageSpec, kExtraStageCount> stages{{
        {"scene_world_precise.vs"_id, "scene_world_precise.vert", src.world_vertex_precise, rhi::ShaderStage::Vertex},
        {"light_rc.cs"_id, "light_rc.comp", src.comp_light_rc, rhi::ShaderStage::Compute},
        {"light_ao_shadow.fs"_id, "light_ao_shadow.frag", src.frag_light_ao_shadow, rhi::ShaderStage::Fragment},
        {"shadow_cast.vs"_id, "shadow_cast.vert", src.vert_shadow_cast, rhi::ShaderStage::Vertex},
        {"shadow_cast.fs"_id, "shadow_cast.frag", src.frag_shadow_cast, rhi::ShaderStage::Fragment},
        {"shadow_atlas.vs"_id, "shadow_atlas.vert", src.vert_shadow_atlas, rhi::ShaderStage::Vertex},
        {"shadow_atlas.fs"_id, "shadow_atlas.frag", src.frag_shadow_atlas, rhi::ShaderStage::Fragment},
        {"shadow_atlas_r32.fs"_id, "shadow_atlas_r32.frag", src.frag_shadow_atlas_r32, rhi::ShaderStage::Fragment},
        {"hd2d_composite_aura.fs"_id, "hd2d_composite_aura.frag", src.frag_hd2d_composite_aura,
         rhi::ShaderStage::Fragment},
        {"aura_seed_bg.fs"_id, "aura_seed_bg.frag", src.frag_aura_seed_bg, rhi::ShaderStage::Fragment},
        {"aura_seed_actor.fs"_id, "aura_seed_actor.frag", src.frag_aura_seed_actor, rhi::ShaderStage::Fragment},
        {"aura_field.fs"_id, "aura_field.frag", src.frag_aura_field, rhi::ShaderStage::Fragment},
        {"aura_resolve.fs"_id, "aura_resolve.frag", src.frag_aura_resolve, rhi::ShaderStage::Fragment},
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
    constexpr usize kAtlasVertex = 5u;
    constexpr usize kAtlasFragment = 6u;
    constexpr usize kAtlasR32Fragment = 7u;
    constexpr usize kCompositeAuraFragment = 8u;
    constexpr usize kAuraSeedBgFragment = 9u;
    constexpr usize kAuraSeedActorFragment = 10u;
    constexpr usize kAuraFieldFragment = 11u;
    constexpr usize kAuraResolveFragment = 12u;
    out.vert_shadow_cast = std::move(results[kCastVertex].blob);
    out.frag_shadow_cast = std::move(results[kCastFragment].blob);
    out.vert_shadow_atlas = std::move(results[kAtlasVertex].blob);
    out.frag_shadow_atlas = std::move(results[kAtlasFragment].blob);
    out.frag_shadow_atlas_r32 = std::move(results[kAtlasR32Fragment].blob);
    out.frag_hd2d_composite_aura = std::move(results[kCompositeAuraFragment].blob);
    out.frag_aura_seed_bg = std::move(results[kAuraSeedBgFragment].blob);
    out.frag_aura_seed_actor = std::move(results[kAuraSeedActorFragment].blob);
    out.frag_aura_field = std::move(results[kAuraFieldFragment].blob);
    out.frag_aura_resolve = std::move(results[kAuraResolveFragment].blob);
    if (!CompileSlangDirOverrides(cache, shader_override_dir, out, error_out)) {
        return std::nullopt;
    }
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
