#include <engine/core/jobs.hpp>
#include <engine/core/profile.hpp>
#include <engine/slang/shader_compiler.hpp>
#include <foundation/host/files.hpp>
#include <foundation/paths/utf8.hpp>

#include "internal.hpp"

#include <array>
#include <cstddef>
#include <filesystem>
#include <iostream>
#include <stdexcept>

namespace engine::client::detail {

namespace {

struct PresentVariant {
    StrId id{};
    cstr path = nullptr;
    cstr body = nullptr;
};

[[nodiscard]] PresentVariant present_variant(PresentationFilter filter) noexcept {
    switch (filter) {
    case PresentationFilter::Linear:
        return {"scene_present_linear.fs"_id, "scene_present_linear.frag", R"(
vec4 sample_filter(vec2 norm_uv) {
    vec2 tex_size = vec2(textureSize(image, 0));
    vec2 coord = clamp(norm_uv, vec2(0.0), vec2(1.0)) * tex_size - vec2(0.5);
    return sample_bilinear_at(coord);
}
)"};
    case PresentationFilter::Sharp:
        return {"scene_present_sharp.fs"_id, "scene_present_sharp.frag", R"(
vec4 sample_filter(vec2 norm_uv) {
    vec2 tex_size = vec2(textureSize(image, 0));
    vec2 clamped_uv = clamp(norm_uv, vec2(0.0), vec2(1.0));
    vec2 coord = clamped_uv * tex_size - vec2(0.5);
    vec2 base = floor(coord);
    vec2 frac = coord - base;
    vec2 footprint = clamp(abs(dFdx(clamped_uv)) * tex_size + abs(dFdy(clamped_uv)) * tex_size,
                           vec2(1e-5), vec2(1.0));
    vec2 weight = clamp((frac - vec2(0.5)) / footprint + vec2(0.5), vec2(0.0), vec2(1.0));
    return sample_bilinear_at(base + weight);
}
)"};
    case PresentationFilter::Cubic:
        return {"scene_present_cubic.fs"_id, "scene_present_cubic.frag", R"(
vec4 catmull_rom_weights(float x) {
    float x2 = x * x;
    float x3 = x2 * x;
    return vec4(
        -0.5 * x + x2 - 0.5 * x3,
        1.0 - 2.5 * x2 + 1.5 * x3,
        0.5 * x + 2.0 * x2 - 1.5 * x3,
        -0.5 * x2 + 0.5 * x3);
}
vec4 sample_filter(vec2 norm_uv) {
    vec2 tex_size = vec2(textureSize(image, 0));
    vec2 coord = clamp(norm_uv, vec2(0.0), vec2(1.0)) * tex_size - vec2(0.5);
    vec2 base = floor(coord);
    vec2 frac = coord - base;
    vec4 wx = catmull_rom_weights(frac.x);
    vec4 wy = catmull_rom_weights(frac.y);
    vec4 sum = vec4(0.0);
    for (int y = 0; y < 4; ++y) {
        for (int x = 0; x < 4; ++x) {
            vec2 index = base + vec2(float(x) - 1.0, float(y) - 1.0);
            sum += fetch_texel(index) * (wx[x] * wy[y]);
        }
    }
    vec4 lo = min(min(fetch_texel(base), fetch_texel(base + vec2(1.0, 0.0))),
                  min(fetch_texel(base + vec2(0.0, 1.0)), fetch_texel(base + vec2(1.0, 1.0))));
    vec4 hi = max(max(fetch_texel(base), fetch_texel(base + vec2(1.0, 0.0))),
                  max(fetch_texel(base + vec2(0.0, 1.0)), fetch_texel(base + vec2(1.0, 1.0))));
    return clamp(sum, lo, hi);
}
)"};
    case PresentationFilter::Crt:
        return {"scene_present_crt.fs"_id, "scene_present_crt.frag", R"(
vec4 sample_filter(vec2 norm_uv) {
    vec2 tex_size = vec2(textureSize(image, 0));
    vec2 coord = clamp(norm_uv, vec2(0.0), vec2(1.0)) * tex_size - vec2(0.5);
    vec4 color = sample_bilinear_at(coord);
    vec4 bleed = 0.25 * (
        sample_bilinear_at(coord + vec2(1.5, 0.0)) +
        sample_bilinear_at(coord - vec2(1.5, 0.0)) +
        sample_bilinear_at(coord + vec2(0.0, 1.5)) +
        sample_bilinear_at(coord - vec2(0.0, 1.5)));
    float luma = dot(bleed.rgb, vec3(0.2126, 0.7152, 0.0722));
    vec3 light_bleed = bleed.rgb * smoothstep(0.35, 0.85, luma) * 0.12;
    const float phase = 2.09439510239;
    float scan = 0.5 + 0.5 * cos(gl_FragCoord.y * phase);
    float scanline = mix(0.90, 1.0, scan) / 0.95;
    float column = floor(gl_FragCoord.x);
    vec3 mask = vec3(
        0.5 + 0.5 * cos(column * phase),
        0.5 + 0.5 * cos((column - 1.0) * phase),
        0.5 + 0.5 * cos((column - 2.0) * phase));
    vec3 mask_gain = vec3(1.0) + (mask - vec3(0.5)) * 0.12;
    vec3 rgb = color.rgb * scanline * mask_gain + light_bleed;
    return vec4(clamp(rgb, vec3(0.0), vec3(1.0)), color.a);
}
)"};
    case PresentationFilter::Scale2x:
        return {"scene_present_scale2x.fs"_id, "scene_present_scale2x.frag", R"(
vec4 sample_filter(vec2 norm_uv) {
    vec2 tex_size = vec2(textureSize(image, 0));
    vec2 cell = clamp(norm_uv, vec2(0.0), vec2(1.0)) * tex_size;
    vec2 cell_floor = floor(cell);
    vec2 local = cell - cell_floor;
    vec2 base = clamp(cell_floor, vec2(0.0), tex_size - vec2(1.0));
    bool right = local.x >= 0.5;
    bool bottom = local.y >= 0.5;
    vec4 p = fetch_texel(base);
    vec4 up = fetch_texel(base + vec2(0.0, -1.0));
    vec4 down = fetch_texel(base + vec2(0.0, 1.0));
    vec4 left = fetch_texel(base + vec2(-1.0, 0.0));
    vec4 right_px = fetch_texel(base + vec2(1.0, 0.0));
    if (all(equal(up, down)) || all(equal(left, right_px))) return p;
    if (!right && !bottom) return all(equal(left, up)) ? left : p;
    if (right && !bottom) return all(equal(up, right_px)) ? right_px : p;
    if (!right && bottom) return all(equal(left, down)) ? left : p;
    return all(equal(down, right_px)) ? right_px : p;
}
)"};
    case PresentationFilter::Nearest:
        break;
    }
    return {};
}

namespace fs = std::filesystem;

constexpr usize kMaxShaderOverrideBytes = usize{1024} * 1024u;

bool resolve_stage_source(StrView override_dir, cstr filename, StrView fallback, Str& out_path, Str& out_source,
                          Str* error_out) {
    out_path = filename;
    out_source.assign(fallback.data(), fallback.size());
    if (override_dir.empty()) return true;
    const fs::path candidate = foundation::paths::path_from_utf8(override_dir) / filename;
    std::error_code ec;
    if (!fs::exists(candidate, ec) || ec || !fs::is_regular_file(candidate, ec) || ec) return true;
    try {
        out_source = foundation::host::read_file(candidate, kMaxShaderOverrideBytes);
        out_path = foundation::paths::path_to_utf8(candidate);
        return true;
    } catch (const std::exception& e) {
        if (error_out) *error_out = Str("shader override read failed for ") + filename + ": " + e.what();
        return false;
    }
}

bool compile_stage(slang::ShaderCache& cache, StrId id, cstr filename, StrView fallback, slang::ShaderStage stage,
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

} // namespace

struct ShaderStageSpec {
    StrId id{};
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

// Compile the shared scene vertex shader and fragment variants, applying optional file overrides.
Opt<CompiledSceneShaders> compile_scene_shaders(PresentationFilter filter, slang::ShaderCache& cache,
                                                StrView shader_override_dir, Str* error_out, core::JobSystem* jobs) {
    ENGINE_PROFILE_ZONE_NAMED("compile_scene_shaders");
    constexpr cstr vertex_source = R"(#version 450
layout(location = 0) in vec3 position;
layout(location = 1) in vec2 texel;
layout(location = 2) in vec4 color;
layout(location = 0) out vec2 uv;
layout(location = 1) out vec4 tint;
void main() {
    gl_Position = vec4(position.x * 2.0 - 1.0, 1.0 - position.y * 2.0, position.z, 1.0);
    tint = color;
    uv = texel;
}
)";
    Str frag_header = R"(#version 450
layout(set = 2, binding = 0) uniform sampler2D image;
)";
    frag_header += R"(
layout(location = 0) in vec2 uv;
layout(location = 1) in vec4 tint;
layout(location = 0) out vec4 pixel;
vec4 sample_image(vec2 texel_uv) {
    return texture(image, texel_uv / vec2(textureSize(image, 0)));
}
vec4 sample_present(vec2 norm_uv) {
    vec2 tex_size = vec2(textureSize(image, 0));
    vec2 center = clamp(floor(norm_uv * tex_size) + vec2(0.5), vec2(0.5), tex_size - vec2(0.5));
    return texture(image, center * (vec2(1.0) / tex_size));
}
)";
    const Str frag_normal_src = frag_header + R"(void main() {
    pixel = tint * sample_image(uv);
}
)";
    const Str frag_cutout_src = frag_header + R"(void main() {
    pixel = tint * sample_image(uv);
    if (pixel.a < 0.5) discard;
}
)";
    const Str frag_flash_src = frag_header + R"(void main() {
    vec4 s = sample_image(uv);
    pixel = vec4(tint.rgb, s.a * tint.a);
}
)";
    const Str frag_flash_cutout_src = frag_header + R"(void main() {
    vec4 s = sample_image(uv);
    float a = s.a * tint.a;
    if (a < 0.5) discard;
    pixel = vec4(tint.rgb, a);
}
)";
    Str frag_present_src = frag_header + R"(void main() {
    pixel = tint * sample_present(uv);
}
)";
    StrId present_id = "scene_present.fs"_id;
    cstr present_path = "scene_present.frag";
    if (const PresentVariant variant = present_variant(filter); variant.body != nullptr) {
        constexpr cstr helpers = R"(
vec4 fetch_texel(vec2 index) {
    vec2 tex_size = vec2(textureSize(image, 0));
    vec2 texel = clamp(index, vec2(0.0), tex_size - vec2(1.0));
    return texture(image, (texel + vec2(0.5)) / tex_size);
}
vec4 sample_bilinear_at(vec2 center_coord) {
    vec2 tex_size = vec2(textureSize(image, 0));
    vec2 coord = clamp(center_coord, vec2(0.0), tex_size - vec2(1.0));
    vec2 base = floor(coord);
    vec2 frac = coord - base;
    vec2 hi = min(base + vec2(1.0), tex_size - vec2(1.0));
    vec4 a = fetch_texel(base);
    vec4 b = fetch_texel(vec2(hi.x, base.y));
    vec4 c = fetch_texel(vec2(base.x, hi.y));
    vec4 d = fetch_texel(hi);
    return mix(mix(a, b, frac.x), mix(c, d, frac.x), frac.y);
}
)";
        frag_present_src = frag_header + helpers + variant.body + R"(void main() {
    pixel = tint * sample_filter(uv);
}
)";
        present_id = variant.id;
        present_path = variant.path;
    }
    const std::array<ShaderStageSpec, 6> stages{{
        {"scene.vs"_id, "scene.vert", vertex_source, slang::ShaderStage::Vertex},
        {"scene.fs"_id, "scene.frag", frag_normal_src, slang::ShaderStage::Fragment},
        {"scene_cutout.fs"_id, "scene_cutout.frag", frag_cutout_src, slang::ShaderStage::Fragment},
        {"scene_flash.fs"_id, "scene_flash.frag", frag_flash_src, slang::ShaderStage::Fragment},
        {"scene_flash_cutout.fs"_id, "scene_flash_cutout.frag", frag_flash_cutout_src, slang::ShaderStage::Fragment},
        {present_id, present_path, frag_present_src, slang::ShaderStage::Fragment},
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

} // namespace engine::client::detail
