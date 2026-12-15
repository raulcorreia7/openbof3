#include "renderer.hpp"

#include <engine/client/platform.hpp>
#include <engine/client/ui.hpp>
#include <engine/core/profile.hpp>
#include <engine/rhi/rhi.hpp>
#include <engine/sim/host_bridge.hpp>
#include <engine/slang/shader_compiler.hpp>

#include <algorithm>
#include <ankerl/unordered_dense.h>
#include <array>
#include <bit>
#include <glm/common.hpp>
#include <iostream>
#include <limits>
#include <vector>

namespace engine::client {

namespace {

using namespace engine::core::literals;
using namespace engine::rhi;

struct Vertex {
    Vec2 position;
    Vec2 texel;
    Vec4 color;
};

// Use texel coordinates so extending the atlas leaves previously built vertices intact.
PipelineHandle create_pipeline(Device& device, TextureFormat format) {
    constexpr cstr vertex_source = R"(#version 450
layout(location = 0) in vec2 position;
layout(location = 1) in vec2 texel;
layout(location = 2) in vec4 color;
layout(location = 0) out vec2 uv;
layout(location = 1) out vec4 tint;
void main() {
    gl_Position = vec4(position.x * 2.0 - 1.0, 1.0 - position.y * 2.0, 0.0, 1.0);
    tint = color;
    uv = texel;
}
)";
    constexpr cstr fragment_source = R"(#version 450
layout(set = 2, binding = 0) uniform sampler2D image;
layout(location = 0) in vec2 uv;
layout(location = 1) in vec4 tint;
layout(location = 0) out vec4 pixel;
void main() {
    pixel = tint * texture(image, uv / vec2(textureSize(image, 0)));
}
)";
    slang::ShaderCache cache;
    const auto vs = cache.compile_or_load(
        {"scene.vs"_id, "scene.vert", vertex_source, "main", slang::ShaderTarget::SpirV, slang::ShaderStage::Vertex});
    const auto fs = cache.compile_or_load({"scene.fs"_id, "scene.frag", fragment_source, "main",
                                           slang::ShaderTarget::SpirV, slang::ShaderStage::Fragment});
    if (!vs || !fs) {
        std::cerr << "Scene shader compilation failed: " << (!vs ? vs.error() : fs.error()) << '\n';
        return {};
    }
    const std::array<VertexAttributeDesc, 3> attributes{{
        {0, 0, VertexFormat::Float2, offsetof(Vertex, position)},
        {1, 0, VertexFormat::Float2, offsetof(Vertex, texel)},
        {2, 0, VertexFormat::Float4, offsetof(Vertex, color)},
    }};
    GraphicsPipelineDesc desc{};
    desc.vertex_spirv = vs->ir_blob;
    desc.fragment_spirv = fs->ir_blob;
    desc.vertex_stride = sizeof(Vertex);
    desc.vertex_attributes = attributes;
    desc.color_format = format;
    desc.enable_blend = true;
    desc.num_fragment_samplers = 1;
    desc.debug_name = "scene";
    return device.create_graphics_pipeline(desc);
}

struct Texture {
    TextureHandle handle{};
    UVec2 size{};
    const byte* resident = nullptr;

    bool resize(Device& device, UVec2 extent, bool target) {
        if (handle && size == extent) return true;
        if (handle) device.destroy_texture(handle);
        resident = nullptr;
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
        // Only immutable, host-owned assets have a stable address across frames.
        if (resident == data.data()) return true;
        if (!device.upload_texture_rgba8(handle, data)) return false;
        resident = image.view.empty() ? nullptr : data.data();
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
        if (path != nullptr) return shaper.load_font_file(path, font_size);
        constexpr std::array fonts{
            "/usr/share/fonts/noto-cjk/NotoSansCJK-Regular.ttc", "/usr/share/fonts/noto/NotoSans-Regular.ttf",
            "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf", "/usr/share/fonts/TTF/DejaVuSans.ttf",
            "/usr/share/fonts/Adwaita/AdwaitaSans-Regular.ttf"};
        return std::ranges::any_of(fonts, [this](cstr font) { return shaper.load_font_file(font, font_size); });
    }

    Opt<Glyph> find(u32 id) {
        if (auto it = glyphs.find(id); it != glyphs.end()) return it->second;
        const auto bitmap = shaper.rasterize_glyph(id);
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
        glyphs.emplace(id, glyph);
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
    ankerl::unordered_dense::map<u32, Glyph> glyphs;
    using Pixel = std::array<u8, 4>;
    std::vector<Pixel> pixels{static_cast<usize>(width) * height, Pixel{255, 255, 255, 0}};
};

struct Batch {
    u32 layer;
    TextureHandle image;
    usize start;
    usize count;
};

struct Scene {
    std::vector<Batch> batches;
    std::vector<Vertex> vertices;

    struct Caption {
        Str text;
        ShapedRun run;
    };
    std::vector<Caption> captions;

    void begin(u32 layer, TextureHandle image = {}) {
        if (!batches.empty() && batches.back().layer == layer && batches.back().image == image) return;
        batches.push_back({layer, image, vertices.size(), 0});
    }

    void rect(Vec2 pos, Vec2 size, Vec4 color, Vec2 texel = white, Vec2 extent = {}) {
        const Vertex a{pos, texel, color};
        const Vertex b{pos + Vec2{size.x, 0}, texel + Vec2{extent.x, 0}, color};
        const Vertex c{pos + size, texel + extent, color};
        const Vertex d{pos + Vec2{0, size.y}, texel + Vec2{0, extent.y}, color};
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
        Vec2 pen{label.x * viewport.x, label.y * viewport.y + 0.85f * font_size * scale};
        begin(label.layer);
        for (const auto& shaped : run.glyphs) {
            const auto glyph = atlas.find(shaped.glyph_id);
            if (!glyph) return false;
            const Vec2 offset{shaped.x_offset, -shaped.y_offset};
            const Vec2 pos = pen + (offset + glyph->bearing) * scale;
            if (glyph->size.x > 0 && glyph->size.y > 0) {
                rect(glm::round(pos) / viewport, glyph->size * scale / viewport, label.rgba, glyph->origin,
                     glyph->size);
            }
            pen += Vec2{shaped.x_advance, -shaped.y_advance} * scale;
        }
        return true;
    }

    bool geometry(const sim::RenderFrameOutput& frame, Span<Texture> images) {
        batches.clear();
        vertices.clear();
        vertices.reserve(frame.triangles.size() * 3 + frame.quads.size() * 6);
        for (const auto& tri : frame.triangles) {
            if (tri.texture > images.size()) return false;
            begin(tri.layer, tri.texture == 0 ? TextureHandle{} : images[tri.texture - 1].handle);
            vertices.push_back({tri.a, tri.texture == 0 ? white : tri.uv_a, tri.rgba});
            vertices.push_back({tri.b, tri.texture == 0 ? white : tri.uv_b, tri.rgba});
            vertices.push_back({tri.c, tri.texture == 0 ? white : tri.uv_c, tri.rgba});
            batches.back().count += 3;
        }
        for (const auto& quad : frame.quads) {
            begin(quad.layer);
            rect({quad.x, quad.y}, {quad.w, quad.h}, quad.rgba);
        }
        for (usize i = 0; i < images.size(); ++i) {
            const auto& image = frame.images[i];
            if (image.w == 0 || image.h == 0) continue;
            begin(image.layer, images[i].handle);
            rect({image.x, image.y}, {image.w, image.h}, Vec4{1.0f}, {}, {image.width, image.height});
        }
        return true;
    }
};

bool capture(Device& device, const Texture& target, cstr path) {
    std::vector<byte> pixels;
    if (!device.download_texture_rgba8(target.handle, pixels) || pixels.size() < 8) return false;
    bool varied = false;
    for (usize i = 4; i < pixels.size(); i += 4) {
        if (pixels[i] != pixels[0] || pixels[i + 1] != pixels[1] || pixels[i + 2] != pixels[2]) {
            varied = true;
            break;
        }
    }
    return varied && save_png_rgba8(path, target.size.x, target.size.y, pixels);
}

} // namespace

struct Renderer::Impl {
    Device device;
    void* window = nullptr;
    PipelineHandle pipeline{};
    SamplerHandle linear{};
    SamplerHandle nearest{};
    Texture offscreen;
    GlyphAtlas atlas;
    Scene scene;
    std::vector<Texture> images;
    BufferHandle buffer{};
    usize capacity = 0;

    ~Impl() {
        if (window != nullptr) device.release_window(window);
    }

    bool prepare(const sim::RenderFrameOutput& frame, UVec2 size) {
        while (images.size() > frame.images.size()) {
            device.destroy_texture(images.back().handle);
            images.pop_back();
        }
        images.resize(frame.images.size());
        for (usize i = 0; i < images.size(); ++i) {
            if (!images[i].upload(device, frame.images[i])) return false;
        }
        if (!scene.geometry(frame, images)) return false;
        scene.captions.resize(frame.labels.size());
        for (usize i = 0; i < frame.labels.size(); ++i) {
            if (!scene.label(atlas, frame.labels[i], size, scene.captions[i])) return false;
        }
        // A movie decoder can begin with a clear-only frame before the first picture.
        if (scene.vertices.empty()) return true;
        if (!atlas.upload(device)) return false;
        std::ranges::sort(scene.batches, {}, [](const Batch& batch) { return std::pair{batch.layer, batch.start}; });
        const auto bytes = std::as_bytes(std::span{scene.vertices});
        if (bytes.size() > std::numeric_limits<u32>::max()) return false;
        if (bytes.size() > capacity) {
            if (buffer) device.destroy_buffer(buffer);
            capacity = std::min<usize>(std::bit_ceil(bytes.size()), std::numeric_limits<u32>::max());
            buffer = device.create_buffer({capacity, sizeof(Vertex), "scene"});
        }
        return device.upload_buffer(buffer, bytes);
    }

    bool render(CommandListHandle cmd, TextureHandle target, Vec4 clear) {
        const std::array targets{target};
        device.cmd_begin_pass(cmd, {"scene", targets, {}, true, clear});
        device.cmd_bind_pipeline(cmd, pipeline);
        bool bound = true;
        for (const auto& batch : scene.batches) {
            if (batch.count == 0) continue;
            const auto texture = batch.image ? batch.image : atlas.texture.handle;
            bound = device.cmd_bind_fragment_sampler(cmd, texture, batch.image ? nearest : linear);
            if (!bound) break;
            device.cmd_bind_vertex_buffer(cmd, buffer, 0, static_cast<u32>(batch.start * sizeof(Vertex)));
            device.cmd_draw(cmd, static_cast<u32>(batch.count));
        }
        device.cmd_end_pass(cmd);
        const auto stats = device.submit(cmd);
        return bound && stats.pass_count > 0 && (scene.vertices.empty() || stats.draw_calls > 0);
    }
};

Renderer::Renderer() = default;
Renderer::~Renderer() = default;

bool Renderer::open(void* window, cstr font_path) {
    if (impl_ || Device::backend() != RhiBackendKind::SdlGpu) return false;
    auto state = std::make_unique<Impl>();
    auto& device = state->device;
    if (!device.is_ready() || !state->atlas.load(font_path)) return false;
    if (window != nullptr && !device.claim_window(window)) return false;
    state->window = window;
    state->pipeline = create_pipeline(device, device.swapchain_format(window));
    state->linear = device.create_sampler({});
    state->nearest = device.create_sampler({false, false});
    if (!device.valid(state->pipeline) || !device.valid(state->linear) || !device.valid(state->nearest)) return false;
    std::cout << "SDL_GPU driver=" << device.driver_name() << (window ? " swapchain" : " offscreen") << '\n';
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
        if (!state.render(device.begin_command_list(), state.offscreen.handle, frame.clear_color)) return false;
        return png_path == nullptr || capture(device, state.offscreen, png_path);
    }
    const auto cmd = device.begin_command_list();
    TextureHandle target{};
    const bool acquired = device.acquire_swapchain_texture(cmd, state.window, target, width, height);
    if (!acquired || !target) {
        (void)device.submit(cmd);
        return acquired;
    }
    return state.render(cmd, target, frame.clear_color);
}

} // namespace engine::client
