#include <engine/client/platform.hpp>
#include <foundation/base/hash.hpp>

#include "internal.hpp"

#include <algorithm>
#include <bit>
#include <cmath>
#include <glm/common.hpp>
#include <vector>

namespace engine::client::detail {

namespace {

constexpr Vec2 white{0.5f, 0.5f};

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

} // namespace

void Scene::begin(u32 layer, TextureHandle image, sim::BlendMode blend, bool depth_test, bool depth_write,
                  bool solid_flash) {
    if (!batches.empty() && !batches.back().use_static_vb && !batches.back().present_image &&
        batches.back().layer == layer && batches.back().image == image && batches.back().blend == blend &&
        batches.back().depth_test == depth_test && batches.back().depth_write == depth_write &&
        batches.back().solid_flash == solid_flash)
        return;
    batches.push_back(
        {layer, image, vertices.size(), 0, false, blend, depth_test, depth_write, solid_flash, false, {}});
}

void Scene::rect(Vec2 pos, Vec2 size, Vec4 color, Vec2 texel, Vec2 extent) {
    const Vertex a{Vec3{pos, 0.0f}, texel, color};
    const Vertex b{Vec3{pos + Vec2{size.x, 0}, 0.0f}, texel + Vec2{extent.x, 0}, color};
    const Vertex c{Vec3{pos + size, 0.0f}, texel + extent, color};
    const Vertex d{Vec3{pos + Vec2{0, size.y}, 0.0f}, texel + Vec2{0, extent.y}, color};
    vertices.insert(vertices.end(), {a, b, c, a, c, d});
    batches.back().count += 6;
}

bool Scene::label(GlyphAtlas& atlas, const sim::RenderLabel& label, Vec2 viewport, Caption& cached) {
    if (label.text.empty()) return true;
    if (label.text != cached.text) {
        cached.run = atlas.shaper.shape_utf8(label.text);
        cached.text = label.text;
    }
    const auto& run = cached.run;
    if (run.glyphs.empty()) return false;
    const f32 available = std::max(0.0f, 0.99f - label.x) * viewport.x;
    const f32 scale = std::min(label.height * viewport.y / font_size, available / std::max(1.0f, run.total_advance_x));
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
                rect((glm::round(pos) + shadow_shift) / viewport, glyph->size * scale / viewport, color, glyph->origin,
                     glyph->size);
            }
            pen += Vec2{shaped.x_advance, -shaped.y_advance} * scale;
        }
        return true;
    };
    if (shadowed && !emit_run({1.5f, 1.5f}, {0.0f, 0.0f, 0.0f, label.rgba.a * 0.88f})) return false;
    return emit_run({0.0f, 0.0f}, label.rgba);
}

bool Scene::geometry(const sim::RenderFrameOutput& frame, Span<Texture> images) {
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
        begin(tri.layer, tri.texture == 0 ? TextureHandle{} : images[tri.texture - 1].handle, tri.blend, tri.depth_test,
              tri.depth_write, tri.solid_flash);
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
            batches.push_back({image.layer, images[i].handle, vertices.size(), 3u, false, sim::BlendMode::Alpha, false,
                               false, false, true, Vec4{image.x, image.y, image.w, image.h}});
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

bool capture(Device& device, const Texture& target, cstr path) {
    std::vector<byte> pixels;
    // A fade or a disabled display can produce an entirely black frame.
    const auto expected = static_cast<usize>(target.size.x) * target.size.y * 4u;
    return device.download_texture_rgba8(target.handle, pixels) && pixels.size() == expected &&
           save_png_rgba8(path, target.size.x, target.size.y, pixels);
}

} // namespace engine::client::detail
