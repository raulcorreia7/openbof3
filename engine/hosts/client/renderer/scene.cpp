#include <engine/base/hash.hpp>
#include <engine/base/quad_geometry.hpp>
#include <engine/client/platform.hpp>

#include "internal.hpp"

#include <algorithm>
#include <bit>
#include <cmath>
#include <glm/common.hpp>
#include <vector>

namespace client::detail {

namespace {

constexpr Vec2 white{0.5f, 0.5f};

void hash_f32(u64& hash, f32 v) noexcept {
    hash = core::fnv1a64_mix_u64(hash, std::bit_cast<u32>(v));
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
    hash = core::fnv1a64_mix_u64(hash, flags);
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

[[nodiscard]] constexpr bool is_static_terrain(const sim::RenderTriangle& tri) noexcept {
    return tri.layer == 1u && tri.texture != 0u;
}

[[nodiscard]] bool same_static_batch(const Batch& batch, TextureHandle tex, const sim::RenderTriangle& tri) noexcept {
    return batch.image == tex && batch.blend == tri.blend && batch.depth_test == tri.depth_test &&
           batch.depth_write == tri.depth_write && batch.solid_flash == tri.solid_flash;
}

void push_triangle_vertices(std::vector<Vertex>& out, const sim::RenderTriangle& tri, bool textured) {
    const Vec4 color_a = apply_blend_color(tri.rgba, tri.blend);
    const Vec4 color_b = tri.has_vertex_colors ? apply_blend_color(tri.rgba_b, tri.blend) : color_a;
    const Vec4 color_c = tri.has_vertex_colors ? apply_blend_color(tri.rgba_c, tri.blend) : color_a;
    out.push_back({Vec3{tri.a, tri.z_a}, textured ? tri.uv_a : white, color_a});
    out.push_back({Vec3{tri.b, tri.z_b}, textured ? tri.uv_b : white, color_b});
    out.push_back({Vec3{tri.c, tri.z_c}, textured ? tri.uv_c : white, color_c});
}

bool scan_static_triangles(Span<const sim::RenderTriangle> triangles, Span<const Texture> images, usize& out_count,
                           u64& out_hash) noexcept {
    out_count = 0u;
    out_hash = core::fnv1a64_offset_basis;
    for (const auto& tri : triangles) {
        if (tri.texture > images.size()) return false;
        if (!is_static_terrain(tri)) continue;
        ++out_count;
        const auto handle = images[tri.texture - 1].handle;
        out_hash = core::fnv1a64_mix_u64(out_hash,
                                         static_cast<u64>(handle.index) | (static_cast<u64>(handle.generation) << 32u));
        hash_triangle_fields(out_hash, tri);
    }
    return true;
}

void rebuild_static_cache(Scene& scene, Span<const sim::RenderTriangle> triangles, Span<const Texture> images,
                          usize static_tri_count, u64 static_hash) {
    if (static_tri_count == 0u) {
        scene.static_batches.clear();
        scene.static_vertices.clear();
        scene.cached_static_count = 0u;
        scene.cached_static_hash = 0u;
        scene.static_vb_dirty = false;
        return;
    }
    if (static_tri_count == scene.cached_static_count && static_hash == scene.cached_static_hash) {
        scene.static_vb_dirty = false;
        return;
    }
    scene.static_batches.clear();
    scene.static_vertices.clear();
    scene.static_vertices.reserve(static_tri_count * kTriangleVertexCount);
    for (const auto& tri : triangles) {
        if (!is_static_terrain(tri)) continue;
        const TextureHandle tex = images[tri.texture - 1].handle;
        if (scene.static_batches.empty() || !same_static_batch(scene.static_batches.back(), tex, tri)) {
            scene.static_batches.push_back({1u,
                                            tex,
                                            scene.static_vertices.size(),
                                            0u,
                                            true,
                                            false,
                                            tri.blend,
                                            tri.depth_test,
                                            tri.depth_write,
                                            tri.solid_flash,
                                            false,
                                            0u,
                                            {}});
        }
        push_triangle_vertices(scene.static_vertices, tri, true);
        scene.static_batches.back().count += kTriangleVertexCount;
    }
    scene.cached_static_count = static_tri_count;
    scene.cached_static_hash = static_hash;
    scene.static_vb_dirty = true;
}

void append_dynamic_triangles(Scene& scene, Span<const sim::RenderTriangle> triangles, Span<const Texture> images) {
    for (const auto& tri : triangles) {
        if (is_static_terrain(tri)) continue;
        const bool textured = tri.texture != 0u;
        scene.begin(tri.layer, textured ? images[tri.texture - 1].handle : TextureHandle{}, tri.blend, tri.depth_test,
                    tri.depth_write, tri.solid_flash);
        push_triangle_vertices(scene.vertices, tri, textured);
        scene.batches.back().count += kTriangleVertexCount;
    }
}

[[nodiscard]] bool can_present_fullscreen(usize image_count, const sim::RenderImage& image) noexcept {
    return image_count == 1 && image.w > 0 && image.h > 0 && image.x >= 0.0f && image.y >= 0.0f &&
           image.x + image.w <= 1.0f && image.y + image.h <= 1.0f;
}

void append_images(Scene& scene, Span<const sim::RenderImage> frame_images, Span<const Texture> images) {
    for (usize i = 0; i < images.size(); ++i) {
        const auto& image = frame_images[i];
        if (image.w == 0 || image.h == 0) continue;
        // A screen image uses one triangle so sampling at texel boundaries is continuous
        // over the entire viewport. Preserve geometry for layered or clipped images.
        if (can_present_fullscreen(images.size(), image)) {
            const auto fullscreen = core::fullscreen_triangle();
            scene.batches.push_back({image.layer, images[i].handle, scene.vertices.size(), fullscreen.size(), false,
                                     false, sim::BlendMode::Alpha, false, false, false, true, scene.next_batch_order++,
                                     Vec4{image.x, image.y, image.w, image.h}});
            for (const auto& v : fullscreen) {
                scene.vertices.push_back({Vec3{v.x, v.y, 0.0f}, Vec2{v.u, v.v}, Vec4{1.0f}});
            }
        } else {
            scene.begin_quads(image.layer, images[i].handle);
            scene.rect({image.x, image.y}, {image.w, image.h}, Vec4{1.0f}, {}, {image.width, image.height});
        }
    }
}

} // namespace

void Scene::begin(u32 layer, TextureHandle image, sim::BlendMode blend, bool depth_test, bool depth_write,
                  bool solid_flash, bool indexed_quads) {
    if (!batches.empty() && !batches.back().use_static_vb && !batches.back().present_image &&
        batches.back().indexed_quads == indexed_quads && batches.back().layer == layer &&
        batches.back().image == image && batches.back().blend == blend && batches.back().depth_test == depth_test &&
        batches.back().depth_write == depth_write && batches.back().solid_flash == solid_flash)
        return;
    const usize start = indexed_quads ? quad_vertices.size() : vertices.size();
    batches.push_back({layer,
                       image,
                       start,
                       0u,
                       false,
                       indexed_quads,
                       blend,
                       depth_test,
                       depth_write,
                       solid_flash,
                       false,
                       next_batch_order++,
                       {}});
}

void Scene::begin_quads(u32 layer, TextureHandle image, sim::BlendMode blend) {
    begin(layer, image, blend, false, false, false, true);
}

void Scene::rect(Vec2 pos, Vec2 size, Vec4 color, Vec2 texel, Vec2 extent) {
    quad_vertices.push_back({Vec3{pos, 0.0f}, texel, color});
    quad_vertices.push_back({Vec3{pos + Vec2{size.x, 0.0f}, 0.0f}, texel + Vec2{extent.x, 0.0f}, color});
    quad_vertices.push_back({Vec3{pos + size, 0.0f}, texel + extent, color});
    quad_vertices.push_back({Vec3{pos + Vec2{0.0f, size.y}, 0.0f}, texel + Vec2{0.0f, extent.y}, color});
    batches.back().count += core::kQuadVertexCount;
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
    begin_quads(label.layer);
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
    quad_vertices.clear();
    next_batch_order = 0u;

    // Separate static terrain layer (layer == 1, textured) for cached static GPU VB reuse.
    usize static_tri_count = 0u;
    u64 static_hash = 0u;
    if (!scan_static_triangles(frame.triangles, images, static_tri_count, static_hash)) return false;

    rebuild_static_cache(*this, frame.triangles, images, static_tri_count, static_hash);
    for (Batch sb : static_batches) {
        sb.order = next_batch_order++;
        batches.push_back(sb);
    }

    vertices.reserve((frame.triangles.size() - static_tri_count) * kTriangleVertexCount);
    quad_vertices.reserve(frame.quads.size() * core::kQuadVertexCount);
    append_dynamic_triangles(*this, frame.triangles, images);
    for (const auto& quad : frame.quads) {
        begin_quads(quad.layer, {}, quad.blend);
        rect({quad.x, quad.y}, {quad.w, quad.h}, apply_blend_color(quad.rgba, quad.blend));
    }
    append_images(*this, frame.images, images);
    return true;
}

bool capture(Device& device, const Texture& target, cstr path) {
    std::vector<byte> pixels;
    // A fade or a disabled display can produce an entirely black frame.
    const auto expected = static_cast<usize>(target.size.x) * target.size.y * 4u;
    return device.download_texture_rgba8(target.handle, pixels) && pixels.size() == expected &&
           save_png_rgba8(path, target.size.x, target.size.y, pixels);
}

} // namespace client::detail
