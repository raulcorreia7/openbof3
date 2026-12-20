#include "renderer.hpp"

#include <engine/client/platform.hpp>
#include <engine/client/ui.hpp>
#include <engine/core/arena.hpp>
#include <engine/core/profile.hpp>
#include <engine/rhi/rhi.hpp>
#include <engine/sim/host_bridge.hpp>
#include <engine/slang/shader_compiler.hpp>
#include <foundation/base/hash.hpp>

#include <algorithm>
#include <ankerl/unordered_dense.h>
#include <array>
#include <bit>
#include <cmath>
#include <filesystem>
#include <glm/common.hpp>
#include <iostream>
#include <limits>
#include <string_view>
#include <vector>

namespace engine::client {

namespace {

using namespace engine::core::literals;
using namespace engine::rhi;

struct Vertex {
    Vec3 position;
    Vec2 texel;
    Vec4 color;
};

struct CompiledSceneShaders {
    std::vector<byte> vertex;
    std::vector<byte> frag_normal;
    std::vector<byte> frag_cutout;
    std::vector<byte> frag_flash;
    std::vector<byte> frag_flash_cutout;
    std::vector<byte> frag_present;
};

[[nodiscard]] constexpr usize pipeline_index(BlendState blend, bool depth_test, bool depth_write,
                                             bool solid_flash) noexcept {
    usize blend_idx = 0u;
    switch (blend) {
    case BlendState::Alpha:
        blend_idx = 0u;
        break;
    case BlendState::Additive:
    case BlendState::QuarterAdditive:
        blend_idx = 1u;
        break;
    case BlendState::Subtractive:
        blend_idx = 2u;
        break;
    }
    return (((blend_idx * 2u + (depth_test ? 1u : 0u)) * 2u + (depth_write ? 1u : 0u)) * 2u) + (solid_flash ? 1u : 0u);
}

[[nodiscard]] constexpr BlendState to_rhi_blend(sim::BlendMode blend) noexcept {
    switch (blend) {
    case sim::BlendMode::Alpha:
        return BlendState::Alpha;
    case sim::BlendMode::Additive:
    case sim::BlendMode::QuarterAdditive:
        return BlendState::Additive;
    case sim::BlendMode::Subtractive:
        return BlendState::Subtractive;
    }
    return BlendState::Alpha;
}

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

// Compile the shared scene vertex shader and fragment variants once per renderer open.
Opt<CompiledSceneShaders> compile_scene_shaders(RhiBackendKind backend_kind, PresentationFilter filter) {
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
    // bgfx splits the Vulkan image and sampler. Both hosts use the same sampling rules.
    constexpr cstr split_sampler = R"(#version 450
layout(set = 0, binding = 2) uniform texture2D image_tex;
layout(set = 0, binding = 18) uniform sampler image_smp;
#define image sampler2D(image_tex, image_smp)
)";
    constexpr cstr combined_sampler = R"(#version 450
layout(set = 2, binding = 0) uniform sampler2D image;
)";
    Str frag_header = backend_kind == RhiBackendKind::Bgfx ? split_sampler : combined_sampler;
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
    slang::ShaderCache cache;
    const auto vs = cache.compile_or_load(
        {"scene.vs"_id, "scene.vert", vertex_source, "main", slang::ShaderTarget::SpirV, slang::ShaderStage::Vertex});
    const auto fn = cache.compile_or_load({"scene.fs"_id, "scene.frag", frag_normal_src, "main",
                                           slang::ShaderTarget::SpirV, slang::ShaderStage::Fragment});
    const auto fc = cache.compile_or_load({"scene_cutout.fs"_id, "scene_cutout.frag", frag_cutout_src, "main",
                                           slang::ShaderTarget::SpirV, slang::ShaderStage::Fragment});
    const auto ff = cache.compile_or_load({"scene_flash.fs"_id, "scene_flash.frag", frag_flash_src, "main",
                                           slang::ShaderTarget::SpirV, slang::ShaderStage::Fragment});
    const auto ffc =
        cache.compile_or_load({"scene_flash_cutout.fs"_id, "scene_flash_cutout.frag", frag_flash_cutout_src, "main",
                               slang::ShaderTarget::SpirV, slang::ShaderStage::Fragment});
    const auto fp = cache.compile_or_load(
        {present_id, present_path, frag_present_src, "main", slang::ShaderTarget::SpirV, slang::ShaderStage::Fragment});
    if (!vs || !fn || !fc || !ff || !ffc || !fp) {
        std::cerr << "Scene shader compilation failed\n";
        return std::nullopt;
    }
    return CompiledSceneShaders{vs->ir_blob, fn->ir_blob, fc->ir_blob, ff->ir_blob, ffc->ir_blob, fp->ir_blob};
}

// Use texel coordinates so extending the atlas leaves previously built vertices intact.
PipelineHandle create_pipeline(Device& device, const CompiledSceneShaders& shaders, TextureFormat format,
                               BlendState blend_state, bool depth_test, bool depth_write, bool solid_flash,
                               bool present_nearest = false) {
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

void hash_f32(u64& hash, f32 v) noexcept {
    hash = foundation::base::fnv1a64_mix_u64(hash, std::bit_cast<u32>(v));
}

void hash_vec2(u64& hash, Vec2 v) noexcept {
    hash_f32(hash, v.x);
    hash_f32(hash, v.y);
}

void hash_vec4(u64& hash, Vec4 v) noexcept {
    hash_f32(hash, v.x);
    hash_f32(hash, v.y);
    hash_f32(hash, v.z);
    hash_f32(hash, v.w);
}

void hash_triangle_fields(u64& hash, const sim::RenderTriangle& tri) noexcept {
    hash_vec2(hash, tri.a);
    hash_vec2(hash, tri.b);
    hash_vec2(hash, tri.c);
    hash_vec4(hash, tri.rgba);
    hash_vec2(hash, tri.uv_a);
    hash_vec2(hash, tri.uv_b);
    hash_vec2(hash, tri.uv_c);
    hash_f32(hash, tri.z_a);
    hash_f32(hash, tri.z_b);
    hash_f32(hash, tri.z_c);
    const u64 flags = (tri.has_vertex_colors ? 1u : 0u) | (tri.depth_test ? 2u : 0u) | (tri.depth_write ? 4u : 0u) |
                      (tri.solid_flash ? 8u : 0u) | (static_cast<u64>(tri.blend) << 4u);
    hash = foundation::base::fnv1a64_mix_u64(hash, flags);
    if (tri.has_vertex_colors) {
        hash_vec4(hash, tri.rgba_b);
        hash_vec4(hash, tri.rgba_c);
    }
}

// Quarter-additive routes through the additive GPU pipeline with 0.25x source alpha for uniform driver behavior.
[[nodiscard]] constexpr Vec4 apply_blend_color(Vec4 rgba, sim::BlendMode blend) noexcept {
    if (blend == sim::BlendMode::QuarterAdditive) {
        rgba.w *= 0.25f;
    }
    return rgba;
}

struct Texture {
    TextureHandle handle{};
    UVec2 size{};
    const byte* resident = nullptr;
    u64 content_hash = 0u;
    usize content_size = 0u;
    bool has_hash = false;

    bool resize(Device& device, UVec2 extent, bool target) {
        if (handle && size == extent) return true;
        if (handle) device.destroy_texture(handle);
        resident = nullptr;
        has_hash = false;
        content_hash = 0u;
        content_size = 0u;
        size = extent;
        handle = device.create_texture(
            {size.x, size.y, 1, TextureFormat::RGBA8Unorm, target ? "capture" : "image", target, !target});
        return device.valid(handle);
    }

    bool upload(Device& device, const sim::RenderImage& image) {
        const auto data = image.view.empty() ? ByteSpan{image.rgba} : image.view;
        if (image.width == 0 || image.height == 0 ||
            static_cast<u64>(image.width) * image.height > std::numeric_limits<u32>::max() / 4 ||
            image.width * image.height * 4 != data.size())
            return false;
        if (!resize(device, {image.width, image.height}, false)) return false;
        // Fast path: immutable host-owned asset with stable address.
        if (!image.view.empty() && resident == data.data() && content_size == data.size()) return true;
        // This cache key lives only on the current GPU device. Hash whole
        // words to avoid a serial dependency for every byte of a moving frame.
        const std::string_view bytes{reinterpret_cast<const char*>(data.data()), data.size()};
        const u64 h = ankerl::unordered_dense::hash<std::string_view>{}(bytes);
        if (has_hash && content_size == data.size() && content_hash == h) return true;
        if (!device.upload_texture_rgba8(handle, data)) return false;
        resident = image.view.empty() ? nullptr : data.data();
        content_hash = h;
        content_size = data.size();
        has_hash = true;
        return true;
    }
};

struct Glyph {
    Vec2 origin;
    Vec2 size;
    Vec2 bearing;
};

constexpr Vec2 white{0.5f, 0.5f};
constexpr u32 font_size = 36;

class GlyphAtlas {
public:
    bool load(cstr path) {
        Str primary_loaded;
        if (path != nullptr) {
            if (!shaper.load_font_file(path, font_size)) return false;
            primary_loaded = path;
        } else {
            constexpr std::array fonts{
                "/usr/share/fonts/noto/NotoSans-Regular.ttf",       "/usr/share/fonts/noto-cjk/NotoSansCJK-Regular.ttc",
                "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf",  "/usr/share/fonts/TTF/DejaVuSans.ttf",
                "/usr/share/fonts/Adwaita/AdwaitaSans-Regular.ttf",
            };
            for (cstr font : fonts) {
                if (shaper.load_font_file(font, font_size)) {
                    primary_loaded = font;
                    break;
                }
            }
            if (primary_loaded.empty()) return false;
        }

        constexpr std::array fallbacks{
            "/usr/share/fonts/noto-cjk/NotoSansCJK-Regular.ttc",
            "/usr/share/fonts/noto/NotoSans-Regular.ttf",
            "/usr/share/fonts/noto/NotoSansArabic-Regular.ttf",
            "/usr/share/fonts/noto/NotoNaskhArabic-Regular.ttf",
            "/usr/share/fonts/noto/NotoSansHebrew-Regular.ttf",
            "/usr/share/fonts/noto/NotoSansDevanagari-Regular.ttf",
            "/usr/share/fonts/noto/NotoSansThai-Regular.ttf",
            "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf",
            "/usr/share/fonts/TTF/DejaVuSans.ttf",
            "/usr/share/fonts/Adwaita/AdwaitaSans-Regular.ttf",
        };
        std::error_code ec;
        for (cstr fb : fallbacks) {
            if (primary_loaded == fb) continue;
            if (!std::filesystem::exists(fb, ec) || ec) continue;
            (void)shaper.add_fallback_font(fb);
        }
        return true;
    }

    Opt<Glyph> find(u32 id, u32 font_index = 0) {
        const u64 key = (u64{font_index} << 32u) | u64{id};
        if (auto it = glyphs.find(key); it != glyphs.end()) return it->second;
        const auto bitmap = shaper.rasterize_glyph(id, font_index);
        if (!bitmap || bitmap->width >= width) return std::nullopt;
        if (x + bitmap->width >= width) {
            x = 1;
            y = bottom;
        }
        bottom = std::max(bottom, y + bitmap->height + 1);
        // Keep a transparent border around glyphs for linear filtering.
        if (bottom > height) {
            height = std::bit_ceil(bottom);
            pixels.resize(static_cast<usize>(width) * height, {255, 255, 255, 0});
        }
        for (u32 row = 0; row < bitmap->height; ++row) {
            for (u32 col = 0; col < bitmap->width; ++col) {
                pixels[(y + row) * width + x + col][3] = bitmap->coverage[row * bitmap->width + col];
            }
        }
        const Glyph glyph{{x, y}, {bitmap->width, bitmap->height}, {bitmap->left, -bitmap->top}};
        x += bitmap->width + 1;
        dirty = true;
        glyphs.emplace(key, glyph);
        return glyph;
    }

    bool upload(Device& device) {
        if (!dirty) return true;
        // A single white texel lets solid shapes share draw calls with text.
        pixels.front()[3] = 255;
        if (!texture.resize(device, {width, height}, false) ||
            !device.upload_texture_rgba8(texture.handle, std::as_bytes(std::span{pixels})))
            return false;
        dirty = false;
        return true;
    }

    TextShaper shaper;
    Texture texture;

private:
    static constexpr u32 width = 1024;
    u32 height = 128;
    u32 x = 2;
    u32 y = 1;
    u32 bottom = 1;
    bool dirty = true;
    ankerl::unordered_dense::map<u64, Glyph> glyphs;
    using Pixel = std::array<u8, 4>;
    std::vector<Pixel> pixels{static_cast<usize>(width) * height, Pixel{255, 255, 255, 0}};
};

struct Batch {
    u32 layer;
    TextureHandle image;
    usize start;
    usize count;
    bool use_static_vb = false;
    sim::BlendMode blend = sim::BlendMode::Alpha;
    bool depth_test = false;
    bool depth_write = false;
    bool solid_flash = false;
    bool present_image = false;
    Vec4 viewport_rect{};
};

struct Scene {
    // Per-frame scratch-backed views (allocated from FrameArena in prepare(), 0 heap allocs steady-state).
    std::vector<Batch> batches;
    std::vector<Vertex> vertices;
    std::vector<Vertex> static_vertices;
    std::vector<Batch> static_batches;
    u64 cached_static_hash = 0u;
    usize cached_static_count = 0u;
    bool static_vb_dirty = true;

    struct Caption {
        Str text;
        ShapedRun run;
    };
    std::vector<Caption> captions;

    void begin(u32 layer, TextureHandle image = {}, sim::BlendMode blend = sim::BlendMode::Alpha,
               bool depth_test = false, bool depth_write = false, bool solid_flash = false) {
        if (!batches.empty() && !batches.back().use_static_vb && !batches.back().present_image &&
            batches.back().layer == layer && batches.back().image == image && batches.back().blend == blend &&
            batches.back().depth_test == depth_test && batches.back().depth_write == depth_write &&
            batches.back().solid_flash == solid_flash)
            return;
        batches.push_back(
            {layer, image, vertices.size(), 0, false, blend, depth_test, depth_write, solid_flash, false, {}});
    }

    void rect(Vec2 pos, Vec2 size, Vec4 color, Vec2 texel = white, Vec2 extent = {}) {
        const Vertex a{Vec3{pos, 0.0f}, texel, color};
        const Vertex b{Vec3{pos + Vec2{size.x, 0}, 0.0f}, texel + Vec2{extent.x, 0}, color};
        const Vertex c{Vec3{pos + size, 0.0f}, texel + extent, color};
        const Vertex d{Vec3{pos + Vec2{0, size.y}, 0.0f}, texel + Vec2{0, extent.y}, color};
        vertices.insert(vertices.end(), {a, b, c, a, c, d});
        batches.back().count += 6;
    }

    bool label(GlyphAtlas& atlas, const sim::RenderLabel& label, Vec2 viewport, Caption& cached) {
        if (label.text.empty()) return true;
        if (label.text != cached.text) {
            cached.run = atlas.shaper.shape_utf8(label.text);
            cached.text = label.text;
        }
        const auto& run = cached.run;
        if (run.glyphs.empty()) return false;
        const f32 available = std::max(0.0f, 0.99f - label.x) * viewport.x;
        const f32 scale =
            std::min(label.height * viewport.y / font_size, available / std::max(1.0f, run.total_advance_x));
        const Vec2 origin{label.x * viewport.x, label.y * viewport.y + 0.85f * font_size * scale};
        begin(label.layer);
        const bool shadowed = std::max({label.rgba.r, label.rgba.g, label.rgba.b}) > 0.35f;
        const auto emit_run = [&](Vec2 shadow_shift, Vec4 color) {
            Vec2 pen = origin;
            for (const auto& shaped : run.glyphs) {
                const auto glyph = atlas.find(shaped.glyph_id, shaped.font_index);
                if (!glyph) return false;
                const Vec2 offset{shaped.x_offset, -shaped.y_offset};
                const Vec2 pos = pen + (offset + glyph->bearing) * scale;
                if (glyph->size.x > 0 && glyph->size.y > 0) {
                    rect((glm::round(pos) + shadow_shift) / viewport, glyph->size * scale / viewport, color,
                         glyph->origin, glyph->size);
                }
                pen += Vec2{shaped.x_advance, -shaped.y_advance} * scale;
            }
            return true;
        };
        if (shadowed && !emit_run({1.5f, 1.5f}, {0.0f, 0.0f, 0.0f, label.rgba.a * 0.88f})) return false;
        return emit_run({0.0f, 0.0f}, label.rgba);
    }

    bool geometry(const sim::RenderFrameOutput& frame, Span<Texture> images) {
        batches.clear();
        vertices.clear();

        // Separate static terrain layer (layer == 1, textured) for cached static GPU VB reuse.
        usize static_tri_count = 0u;
        u64 static_hash = foundation::base::fnv1a64_offset_basis;
        for (const auto& tri : frame.triangles) {
            if (tri.texture > images.size()) return false;
            if (tri.layer == 1u && tri.texture != 0u) {
                ++static_tri_count;
                static_hash = foundation::base::fnv1a64_mix_u64(
                    static_hash, static_cast<u64>(images[tri.texture - 1].handle.index) |
                                     (static_cast<u64>(images[tri.texture - 1].handle.generation) << 32u));
                hash_triangle_fields(static_hash, tri);
            }
        }

        if (static_tri_count == 0u) {
            static_batches.clear();
            static_vertices.clear();
            cached_static_count = 0u;
            cached_static_hash = 0u;
            static_vb_dirty = false;
        } else if (static_tri_count != cached_static_count || static_hash != cached_static_hash) {
            static_batches.clear();
            static_vertices.clear();
            static_vertices.reserve(static_tri_count * 3u);
            for (const auto& tri : frame.triangles) {
                if (tri.layer != 1u || tri.texture == 0u) continue;
                const TextureHandle tex = images[tri.texture - 1].handle;
                const Vec4 color_a = apply_blend_color(tri.rgba, tri.blend);
                const Vec4 color_b = tri.has_vertex_colors ? apply_blend_color(tri.rgba_b, tri.blend) : color_a;
                const Vec4 color_c = tri.has_vertex_colors ? apply_blend_color(tri.rgba_c, tri.blend) : color_a;
                if (static_batches.empty() || static_batches.back().image != tex ||
                    static_batches.back().blend != tri.blend || static_batches.back().depth_test != tri.depth_test ||
                    static_batches.back().depth_write != tri.depth_write ||
                    static_batches.back().solid_flash != tri.solid_flash) {
                    static_batches.push_back({1u, tex, static_vertices.size(), 0u, true, tri.blend, tri.depth_test,
                                              tri.depth_write, tri.solid_flash});
                }
                static_vertices.push_back({Vec3{tri.a, tri.z_a}, tri.uv_a, color_a});
                static_vertices.push_back({Vec3{tri.b, tri.z_b}, tri.uv_b, color_b});
                static_vertices.push_back({Vec3{tri.c, tri.z_c}, tri.uv_c, color_c});
                static_batches.back().count += 3u;
            }
            cached_static_count = static_tri_count;
            cached_static_hash = static_hash;
            static_vb_dirty = true;
        } else {
            static_vb_dirty = false;
        }

        for (const auto& sb : static_batches) batches.push_back(sb);

        vertices.reserve((frame.triangles.size() - static_tri_count) * 3 + frame.quads.size() * 6);
        for (const auto& tri : frame.triangles) {
            if (tri.layer == 1u && tri.texture != 0u) continue;
            const Vec4 color_a = apply_blend_color(tri.rgba, tri.blend);
            const Vec4 color_b = tri.has_vertex_colors ? apply_blend_color(tri.rgba_b, tri.blend) : color_a;
            const Vec4 color_c = tri.has_vertex_colors ? apply_blend_color(tri.rgba_c, tri.blend) : color_a;
            begin(tri.layer, tri.texture == 0 ? TextureHandle{} : images[tri.texture - 1].handle, tri.blend,
                  tri.depth_test, tri.depth_write, tri.solid_flash);
            vertices.push_back({Vec3{tri.a, tri.z_a}, tri.texture == 0 ? white : tri.uv_a, color_a});
            vertices.push_back({Vec3{tri.b, tri.z_b}, tri.texture == 0 ? white : tri.uv_b, color_b});
            vertices.push_back({Vec3{tri.c, tri.z_c}, tri.texture == 0 ? white : tri.uv_c, color_c});
            batches.back().count += 3;
        }
        for (const auto& quad : frame.quads) {
            begin(quad.layer, {}, quad.blend);
            rect({quad.x, quad.y}, {quad.w, quad.h}, apply_blend_color(quad.rgba, quad.blend));
        }
        for (usize i = 0; i < images.size(); ++i) {
            const auto& image = frame.images[i];
            if (image.w == 0 || image.h == 0) continue;
            // A screen image uses one triangle so sampling at texel boundaries is continuous
            // over the entire viewport. Preserve geometry for layered or clipped images.
            if (images.size() == 1 && image.w > 0 && image.h > 0 && image.x >= 0.0f && image.y >= 0.0f &&
                image.x + image.w <= 1.0f && image.y + image.h <= 1.0f) {
                batches.push_back({image.layer, images[i].handle, vertices.size(), 3u, false, sim::BlendMode::Alpha,
                                   false, false, false, true, Vec4{image.x, image.y, image.w, image.h}});
                vertices.push_back({Vec3{0.0f, 0.0f, 0.0f}, Vec2{0.0f, 0.0f}, Vec4{1.0f}});
                vertices.push_back({Vec3{2.0f, 0.0f, 0.0f}, Vec2{2.0f, 0.0f}, Vec4{1.0f}});
                vertices.push_back({Vec3{0.0f, 2.0f, 0.0f}, Vec2{0.0f, 2.0f}, Vec4{1.0f}});
            } else {
                begin(image.layer, images[i].handle);
                rect({image.x, image.y}, {image.w, image.h}, Vec4{1.0f}, {}, {image.width, image.height});
            }
        }
        return true;
    }
};

bool capture(Device& device, const Texture& target, cstr path) {
    std::vector<byte> pixels;
    // A fade or a disabled display can produce an entirely black frame.
    const auto expected = static_cast<usize>(target.size.x) * target.size.y * 4u;
    return device.download_texture_rgba8(target.handle, pixels) && pixels.size() == expected &&
           save_png_rgba8(path, target.size.x, target.size.y, pixels);
}

} // namespace

struct Renderer::Impl {
    Device device;
    void* window = nullptr;
    std::array<PipelineHandle, 24> pipelines{};
    PipelineHandle present_pipeline{};
    SamplerHandle linear{};
    SamplerHandle nearest{};
    Texture offscreen;
    TextureHandle depth{};
    UVec2 depth_size{};
    GlyphAtlas atlas;
    Scene scene;
    std::vector<Texture> images;
    BufferHandle buffer{};
    usize capacity = 0;
    BufferHandle static_buffer{};
    usize static_capacity = 0;

    ~Impl() {
        if (depth) device.destroy_texture(depth);
        if (window != nullptr) device.release_window(window);
    }

    bool ensure_depth(UVec2 extent) {
        if (depth && depth_size == extent) return true;
        if (depth) device.destroy_texture(depth);
        depth_size = extent;
        depth = device.create_texture({extent.x, extent.y, 1u, TextureFormat::D32Float, "scene_depth", false, false});
        return device.valid(depth);
    }

    bool prepare(const sim::RenderFrameOutput& frame, UVec2 size) {
        device.begin_upload_batch();
        while (images.size() > frame.images.size()) {
            device.destroy_texture(images.back().handle);
            images.pop_back();
        }
        images.resize(frame.images.size());
        for (usize i = 0; i < images.size(); ++i) {
            if (!images[i].upload(device, frame.images[i])) {
                (void)device.end_upload_batch();
                return false;
            }
        }
        if (!scene.geometry(frame, images)) {
            (void)device.end_upload_batch();
            return false;
        }
        scene.captions.resize(frame.labels.size());
        for (usize i = 0; i < frame.labels.size(); ++i) {
            if (!scene.label(atlas, frame.labels[i], size, scene.captions[i])) {
                (void)device.end_upload_batch();
                return false;
            }
        }
        // A movie decoder can begin with a clear-only frame before the first picture.
        if (scene.vertices.empty() && scene.static_vertices.empty()) return device.end_upload_batch();
        if (!atlas.upload(device)) {
            (void)device.end_upload_batch();
            return false;
        }
        std::ranges::sort(scene.batches, {}, [](const Batch& batch) {
            return std::tuple{batch.layer, !batch.depth_write, !batch.use_static_vb, batch.start};
        });

        if (!scene.static_vertices.empty() && scene.static_vb_dirty) {
            const auto static_bytes = std::as_bytes(std::span{scene.static_vertices});
            if (static_bytes.size() > std::numeric_limits<u32>::max()) {
                (void)device.end_upload_batch();
                return false;
            }
            if (static_bytes.size() > static_capacity) {
                if (static_buffer) device.destroy_buffer(static_buffer);
                static_capacity = std::min<usize>(std::bit_ceil(static_bytes.size()), std::numeric_limits<u32>::max());
                static_buffer = device.create_buffer({static_capacity, sizeof(Vertex), "scene_static"});
            }
            if (!device.upload_buffer(static_buffer, static_bytes)) {
                (void)device.end_upload_batch();
                return false;
            }
            scene.static_vb_dirty = false;
        }

        if (!scene.vertices.empty()) {
            const auto bytes = std::as_bytes(std::span{scene.vertices});
            if (bytes.size() > std::numeric_limits<u32>::max()) {
                (void)device.end_upload_batch();
                return false;
            }
            if (bytes.size() > capacity) {
                if (buffer) device.destroy_buffer(buffer);
                capacity = std::min<usize>(std::bit_ceil(bytes.size()), std::numeric_limits<u32>::max());
                buffer = device.create_buffer({capacity, sizeof(Vertex), "scene"});
            }
            if (!device.upload_buffer(buffer, bytes)) {
                (void)device.end_upload_batch();
                return false;
            }
        }
        return device.end_upload_batch();
    }

    [[nodiscard]] PipelineHandle pipeline_for(sim::BlendMode blend, bool depth_test, bool depth_write,
                                              bool solid_flash) const noexcept {
        return pipelines[pipeline_index(to_rhi_blend(blend), depth_test, depth_write, solid_flash)];
    }

    bool render(CommandListHandle cmd, TextureHandle target, UVec2 extent, Vec4 clear) {
        if (!ensure_depth(extent)) return false;
        const std::array targets{target};
        device.cmd_begin_pass(cmd, {"scene", targets, depth, true, clear, true, 1.0f});
        PipelineHandle bound_pipeline{};
        bool custom_viewport = false;
        const Viewport full_viewport{0.0f, 0.0f, static_cast<f32>(extent.x), static_cast<f32>(extent.y), 0.0f, 1.0f};
        bool bound = true;
        for (const auto& batch : scene.batches) {
            if (batch.count == 0) continue;
            const PipelineHandle desired =
                batch.present_image ? present_pipeline
                                    : pipeline_for(batch.blend, batch.depth_test, batch.depth_write, batch.solid_flash);
            if (desired != bound_pipeline) {
                device.cmd_bind_pipeline(cmd, desired);
                bound_pipeline = desired;
            }
            if (batch.present_image) {
                const Viewport vp{std::round(batch.viewport_rect.x * static_cast<f32>(extent.x)),
                                  std::round(batch.viewport_rect.y * static_cast<f32>(extent.y)),
                                  std::max(1.0f, std::round(batch.viewport_rect.z * static_cast<f32>(extent.x))),
                                  std::max(1.0f, std::round(batch.viewport_rect.w * static_cast<f32>(extent.y))),
                                  0.0f,
                                  1.0f};
                device.cmd_set_viewport(cmd, vp);
                custom_viewport = true;
            } else if (custom_viewport) {
                device.cmd_set_viewport(cmd, full_viewport);
                custom_viewport = false;
            }
            const auto texture = batch.image ? batch.image : atlas.texture.handle;
            const auto sampler = (batch.image && !batch.present_image) ? nearest : linear;
            bound = device.cmd_bind_fragment_sampler(cmd, texture, sampler);
            if (!bound) break;
            const BufferHandle vb = batch.use_static_vb ? static_buffer : buffer;
            device.cmd_bind_vertex_buffer(cmd, vb, 0, static_cast<u32>(batch.start * sizeof(Vertex)));
            device.cmd_draw(cmd, static_cast<u32>(batch.count));
        }
        device.cmd_end_pass(cmd);
        const auto stats = device.submit(cmd);
        return bound && stats.pass_count > 0 &&
               ((scene.vertices.empty() && scene.static_vertices.empty()) || stats.draw_calls > 0);
    }
};

Renderer::Renderer() = default;
Renderer::~Renderer() = default;

usize Renderer::quad_capacity() noexcept {
    // The device accepts a 32-bit vertex buffer byte count. One quad expands
    // into two triangles, independent of resolution and screen coverage.
    return std::numeric_limits<u32>::max() / (6 * sizeof(Vertex));
}

bool Renderer::open(void* window, cstr font_path, PresentationFilter filter) {
    const RhiBackendKind backend_kind = Device::backend();
    if (impl_ || (backend_kind != RhiBackendKind::SdlGpu && backend_kind != RhiBackendKind::Bgfx)) return false;
    auto state = std::make_unique<Impl>();
    auto& device = state->device;
    if (!device.is_ready() || !state->atlas.load(font_path)) return false;
    if (window != nullptr && !device.claim_window(window)) return false;
    state->window = window;
    const auto shaders = compile_scene_shaders(backend_kind, filter);
    if (!shaders) return false;
    const TextureFormat format = device.swapchain_format(window);
    constexpr std::array blends{BlendState::Alpha, BlendState::Additive, BlendState::Subtractive};
    for (const BlendState blend : blends) {
        for (const bool dt : {false, true}) {
            for (const bool dw : {false, true}) {
                for (const bool flash : {false, true}) {
                    const PipelineHandle pso = create_pipeline(device, *shaders, format, blend, dt, dw, flash);
                    if (!device.valid(pso)) return false;
                    state->pipelines[pipeline_index(blend, dt, dw, flash)] = pso;
                }
            }
        }
    }
    state->present_pipeline = create_pipeline(device, *shaders, format, BlendState::Alpha, false, false, false, true);
    if (!device.valid(state->present_pipeline)) return false;
    state->linear = device.create_sampler({});
    state->nearest = device.create_sampler({false, false});
    if (!device.valid(state->linear) || !device.valid(state->nearest)) return false;
    const cstr backend_label = backend_kind == RhiBackendKind::Bgfx ? "bgfx driver=" : "SDL_GPU driver=";
    std::cout << backend_label << device.driver_name() << (window ? " swapchain" : " offscreen") << '\n';
    impl_ = std::move(state);
    return true;
}

bool Renderer::draw(const sim::RenderFrameOutput& frame, u32 width, u32 height, cstr png_path) {
    ENGINE_PROFILE_ZONE_NAMED("renderer_draw");
    if (!impl_ || width == 0 || height == 0 || (impl_->window != nullptr && png_path != nullptr)) return false;
    auto& state = *impl_;
    if (!state.prepare(frame, {width, height})) return false;
    auto& device = state.device;
    if (state.window == nullptr) {
        if (!state.offscreen.resize(device, {width, height}, true)) return false;
        if (!state.render(device.begin_command_list(), state.offscreen.handle, {width, height}, frame.clear_color))
            return false;
        return png_path == nullptr || capture(device, state.offscreen, png_path);
    }
    const auto cmd = device.begin_command_list();
    TextureHandle target{};
    const bool acquired = device.acquire_swapchain_texture(cmd, state.window, target, width, height);
    if (!acquired || !target) {
        (void)device.submit(cmd);
        return acquired;
    }
    return state.render(cmd, target, {width, height}, frame.clear_color);
}

} // namespace engine::client
