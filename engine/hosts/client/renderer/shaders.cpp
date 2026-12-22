#include <engine/base/jobs.hpp>
#include <engine/base/paths/utf8.hpp>
#include <engine/base/platform/files.hpp>
#include <engine/base/profile.hpp>
#include <engine/slang/shader_compiler.hpp>

#include "shader_sources.hpp"

#include <array>
#include <cstddef>
#include <filesystem>
#include <iostream>
#include <stdexcept>

namespace client::detail {

namespace {

namespace fs = std::filesystem;

constexpr usize kMaxShaderOverrideBytes = usize{1024} * 1024u;

bool resolve_stage_source(StrView override_dir, cstr filename, StrView fallback, Str& out_path, Str& out_source,
                          Str* error_out) {
    out_path = filename;
    out_source.assign(fallback.data(), fallback.size());
    if (override_dir.empty()) return true;
    const fs::path candidate = core::path_from_utf8(override_dir) / filename;
    std::error_code ec;
    if (!fs::exists(candidate, ec) || ec || !fs::is_regular_file(candidate, ec) || ec) return true;
    try {
        out_source = platform::read_file(candidate, kMaxShaderOverrideBytes);
        out_path = core::path_to_utf8(candidate);
        return true;
    } catch (const std::exception& e) {
        if (error_out) *error_out = Str("shader override read failed for ") + filename + ": " + e.what();
        return false;
    }
}

bool compile_stage(slang::ShaderCache& cache, StrID id, cstr filename, StrView fallback, slang::ShaderStage stage,
                   StrView override_dir, std::vector<byte>& out_blob, Str* error_out) {
    Str path;
    Str source;
    if (!resolve_stage_source(override_dir, filename, fallback, path, source, error_out)) return false;
    const slang::ShaderCompileRequest req{id, path, source, "main", slang::ShaderTarget::SpirV, stage};
    const auto compiled = cache.compile_or_load(req);
    if (!compiled) {
        if (error_out) *error_out = Str("shader ") + path + ": " + compiled.error();
        return false;
    }
    out_blob = compiled->ir_blob;
    return true;
}

struct ShaderStageSpec {
    StrID id{};
    cstr filename = nullptr;
    StrView fallback{};
    slang::ShaderStage stage = slang::ShaderStage::Fragment;
};

struct ShaderStageResult {
    std::vector<byte> blob;
    Str error;
    bool ok = false;
};

bool compile_stage_result(slang::ShaderCache& cache, const ShaderStageSpec& spec, StrView override_dir,
                          ShaderStageResult& out) {
    out.ok =
        compile_stage(cache, spec.id, spec.filename, spec.fallback, spec.stage, override_dir, out.blob, &out.error);
    return out.ok;
}

} // namespace

// Compile the shared scene vertex shader and fragment variants, applying optional file overrides.
Opt<CompiledSceneShaders> compile_scene_shaders(PresentationFilter filter, slang::ShaderCache& cache,
                                                StrView shader_override_dir, Str* error_out, core::JobSystem* jobs) {
    ENGINE_PROFILE_ZONE_NAMED("compile_scene_shaders");
    const SceneShaderSources src = build_scene_shader_sources(filter);
    const std::array<ShaderStageSpec, 6> stages{{
        {"scene.vs"_id, "scene.vert", src.vertex, slang::ShaderStage::Vertex},
        {"scene.fs"_id, "scene.frag", src.frag_normal, slang::ShaderStage::Fragment},
        {"scene_cutout.fs"_id, "scene_cutout.frag", src.frag_cutout, slang::ShaderStage::Fragment},
        {"scene_flash.fs"_id, "scene_flash.frag", src.frag_flash, slang::ShaderStage::Fragment},
        {"scene_flash_cutout.fs"_id, "scene_flash_cutout.frag", src.frag_flash_cutout, slang::ShaderStage::Fragment},
        {src.present_id, src.present_path, src.frag_present, slang::ShaderStage::Fragment},
    }};
    std::array<ShaderStageResult, stages.size()> results{};
    if (jobs != nullptr) {
        // Each worker chunk uses a private ShaderCache so shaderc::Compiler state is never shared across threads.
        jobs->parallel_for(static_cast<u32>(stages.size()), 1u, [&](u32 start, u32 end, u32) {
            slang::ShaderCache worker_cache;
            for (u32 i = start; i < end; ++i) {
                (void)compile_stage_result(worker_cache, stages[i], shader_override_dir, results[i]);
            }
        });
    } else {
        for (usize i = 0; i < stages.size(); ++i) {
            if (!compile_stage_result(cache, stages[i], shader_override_dir, results[i])) break;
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
    CompiledSceneShaders out{};
    out.vertex = std::move(results[0].blob);
    out.frag_normal = std::move(results[1].blob);
    out.frag_cutout = std::move(results[2].blob);
    out.frag_flash = std::move(results[3].blob);
    out.frag_flash_cutout = std::move(results[4].blob);
    out.frag_present = std::move(results[5].blob);
    return out;
}

// Use texel coordinates so extending the atlas leaves previously built vertices intact.
PipelineHandle create_pipeline(Device& device, const CompiledSceneShaders& shaders, TextureFormat format,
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
    return device.create_graphics_pipeline(desc);
}

} // namespace client::detail
