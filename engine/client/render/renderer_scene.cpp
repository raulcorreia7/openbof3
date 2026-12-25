#include <engine/client/platform.hpp>
#include <engine/core/hash.hpp>
#include <engine/core/quad_geometry.hpp>

#include "renderer_internal.hpp"

#include <algorithm>
#include <bit>
#include <cmath>
#include <vector>

namespace client::detail {

namespace {

constexpr Vec2 kWhite{0.5f, 0.5f};

void HashF32(u64& hash, f32 v) noexcept {
    hash = core::Fnv1a64MixU64(hash, std::bit_cast<u32>(v));
}

void HashVec2(u64& hash, Vec2 v) noexcept {
    HashF32(hash, v.x);
    HashF32(hash, v.y);
}

void HashVec4(u64& hash, Vec4 v) noexcept {
    HashF32(hash, v.x);
    HashF32(hash, v.y);
    HashF32(hash, v.z);
    HashF32(hash, v.w);
}

void HashTriangleFields(u64& hash, const sim::RenderTriangle& tri) noexcept {
    HashVec2(hash, tri.a);
    HashVec2(hash, tri.b);
    HashVec2(hash, tri.c);
    HashVec4(hash, tri.rgba);
    HashVec2(hash, tri.uv_a);
    HashVec2(hash, tri.uv_b);
    HashVec2(hash, tri.uv_c);
    HashF32(hash, tri.z_a);
    HashF32(hash, tri.z_b);
    HashF32(hash, tri.z_c);
    const u64 flags = (tri.has_vertex_colors ? 1u : 0u) | (tri.depth_test ? 2u : 0u) | (tri.depth_write ? 4u : 0u) |
                      (tri.solid_flash ? 8u : 0u) | (static_cast<u64>(tri.blend) << 4u);
    hash = core::Fnv1a64MixU64(hash, flags);
    if (tri.has_vertex_colors) {
        HashVec4(hash, tri.rgba_b);
        HashVec4(hash, tri.rgba_c);
    }
}

// Quarter-additive routes through the additive GPU pipeline with 0.25x source alpha for uniform driver behavior.
[[nodiscard]] constexpr Vec4 ApplyBlendColor(Vec4 rgba, sim::BlendMode blend) noexcept {
    constexpr f32 kQuarterAlpha = 0.25f;
    if (blend == sim::BlendMode::QuarterAdditive) {
        rgba.w *= kQuarterAlpha;
    }
    return rgba;
}

[[nodiscard]] constexpr bool IsStaticTerrain(const sim::RenderTriangle& tri) noexcept {
    return tri.layer == 1u && tri.texture != 0u;
}

[[nodiscard]] bool SameStaticBatch(const Batch& batch, TextureHandle tex, const sim::RenderTriangle& tri) noexcept {
    return batch.image == tex && batch.blend == tri.blend && batch.depth_test == tri.depth_test &&
           batch.depth_write == tri.depth_write && batch.solid_flash == tri.solid_flash;
}

void PushTriangleVertices(std::vector<Vertex>& out, const sim::RenderTriangle& tri, bool textured) {
    const Vec4 color_a = ApplyBlendColor(tri.rgba, tri.blend);
    const Vec4 color_b = tri.has_vertex_colors ? ApplyBlendColor(tri.rgba_b, tri.blend) : color_a;
    const Vec4 color_c = tri.has_vertex_colors ? ApplyBlendColor(tri.rgba_c, tri.blend) : color_a;
    out.push_back({Vec3{tri.a, tri.z_a}, textured ? tri.uv_a : kWhite, color_a});
    out.push_back({Vec3{tri.b, tri.z_b}, textured ? tri.uv_b : kWhite, color_b});
    out.push_back({Vec3{tri.c, tri.z_c}, textured ? tri.uv_c : kWhite, color_c});
}

bool ScanStaticTriangles(Span<const sim::RenderTriangle> triangles, Span<const Texture> images, usize& out_count,
                         u64& out_hash) noexcept {
    out_count = 0u;
    out_hash = core::kFnv1a64OffsetBasis;
    for (const auto& tri : triangles) {
        if (tri.texture > images.size()) return false;
        if (!IsStaticTerrain(tri)) continue;
        ++out_count;
        const auto handle = images[tri.texture - 1].handle;
        constexpr u32 kGenerationShift = 32u;
        out_hash = core::Fnv1a64MixU64(out_hash, static_cast<u64>(handle.index) |
                                                     (static_cast<u64>(handle.generation) << kGenerationShift));
        HashTriangleFields(out_hash, tri);
    }
    return true;
}

void RebuildStaticCache(Scene& scene, Span<const sim::RenderTriangle> triangles, Span<const Texture> images,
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
        if (!IsStaticTerrain(tri)) continue;
        const TextureHandle tex = images[tri.texture - 1].handle;
        if (scene.static_batches.empty() || !SameStaticBatch(scene.static_batches.back(), tex, tri)) {
            scene.static_batches.push_back({1u,
                                            tex,
                                            {},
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
        PushTriangleVertices(scene.static_vertices, tri, true);
        scene.static_batches.back().count += kTriangleVertexCount;
    }
    scene.cached_static_count = static_tri_count;
    scene.cached_static_hash = static_hash;
    scene.static_vb_dirty = true;
}

void AppendDynamicTriangles(Scene& scene, Span<const sim::RenderTriangle> triangles, Span<const Texture> images) {
    for (const auto& tri : triangles) {
        if (IsStaticTerrain(tri)) continue;
        const bool textured = tri.texture != 0u;
        scene.begin(tri.layer, textured ? images[tri.texture - 1].handle : TextureHandle{}, tri.blend, tri.depth_test,
                    tri.depth_write, tri.solid_flash);
        PushTriangleVertices(scene.vertices, tri, textured);
        scene.batches.back().count += kTriangleVertexCount;
    }
}

[[nodiscard]] bool CanPresentFullscreen(usize image_count, const sim::RenderImage& image) noexcept {
    return image_count == 1 && image.w > 0 && image.h > 0 && image.x >= 0.0f && image.y >= 0.0f &&
           image.x + image.w <= 1.0f && image.y + image.h <= 1.0f;
}

void AppendImages(Scene& scene, Span<const sim::RenderImage> frame_images, Span<const Texture> images) {
    for (usize i = 0; i < images.size(); ++i) {
        const auto& image = frame_images[i];
        if (image.w == 0 || image.h == 0) continue;
        // A screen image uses one triangle so sampling at texel boundaries is continuous
        // over the entire viewport. Preserve geometry for layered or clipped images.
        if (CanPresentFullscreen(images.size(), image)) {
            const auto fullscreen = core::FullscreenTriangle();
            scene.batches.push_back({image.layer,
                                     images[i].handle,
                                     {},
                                     scene.vertices.size(),
                                     fullscreen.size(),
                                     false,
                                     false,
                                     sim::BlendMode::Alpha,
                                     false,
                                     false,
                                     false,
                                     true,
                                     scene.next_batch_order++,
                                     Vec4{image.x, image.y, image.w, image.h}});
            for (const auto& v : fullscreen) {
                scene.vertices.push_back({Vec3{v.x, v.y, 0.0f}, Vec2{v.u, v.v}, Vec4{1.0f}});
            }
        } else {
            scene.BeginQuads(image.layer, images[i].handle);
            scene.Rect({image.x, image.y}, {image.w, image.h}, Vec4{1.0f}, {}, {image.width, image.height});
        }
    }
}

} // namespace

void Scene::begin(u32 layer, TextureHandle image, sim::BlendMode blend, bool depth_test, bool depth_write,
                  bool solid_flash, bool indexed_quads, TextureHandle brightmap) {
    if (!batches.empty() && !batches.back().use_static_vb && !batches.back().present_image &&
        batches.back().indexed_quads == indexed_quads && batches.back().layer == layer &&
        batches.back().image == image && batches.back().brightmap == brightmap && batches.back().blend == blend &&
        batches.back().depth_test == depth_test && batches.back().depth_write == depth_write &&
        batches.back().solid_flash == solid_flash)
        return;
    const usize start = indexed_quads ? quad_vertices.size() : vertices.size();
    batches.push_back({layer,
                       image,
                       brightmap,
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

void Scene::BeginQuads(u32 layer, TextureHandle image, sim::BlendMode blend) {
    begin(layer, image, blend, false, false, false, true);
}

void Scene::Rect(Vec2 pos, Vec2 size, Vec4 color, Vec2 texel, Vec2 extent) {
    quad_vertices.push_back({Vec3{pos, 0.0f}, texel, color});
    quad_vertices.push_back({Vec3{pos + Vec2{size.x, 0.0f}, 0.0f}, texel + Vec2{extent.x, 0.0f}, color});
    quad_vertices.push_back({Vec3{pos + size, 0.0f}, texel + extent, color});
    quad_vertices.push_back({Vec3{pos + Vec2{0.0f, size.y}, 0.0f}, texel + Vec2{0.0f, extent.y}, color});
    batches.back().count += core::kQuadVertexCount;
}

bool Scene::Label(GlyphAtlas& atlas, const sim::RenderLabel& label, Vec2 viewport, Caption& cached) {
    if (label.text.empty()) return true;
    if (label.text != cached.text) {
        cached.run = atlas.shaper.ShapeUtf8(label.text);
        cached.text = label.text;
    }
    const auto& run = cached.run;
    if (run.glyphs.empty()) return false;
    const f32 available = std::max(0.0f, 0.99f - label.x) * viewport.x;
    const f32 scale = std::min(label.height * viewport.y / kFontSize, available / std::max(1.0f, run.total_advance_x));
    const Vec2 origin{label.x * viewport.x, label.y * viewport.y + 0.85f * kFontSize * scale};
    BeginQuads(label.layer);
    const bool shadowed = std::max({label.rgba.x, label.rgba.y, label.rgba.z}) > 0.35f;
    const auto emit_run = [&](Vec2 shadow_shift, Vec4 color) {
        Vec2 pen = origin;
        for (const auto& shaped : run.glyphs) {
            const auto glyph = atlas.find(shaped.glyph_id, shaped.font_index);
            if (!glyph) return false;
            const Vec2 offset{shaped.x_offset, -shaped.y_offset};
            const Vec2 pos = pen + (offset + glyph->bearing) * scale;
            if (glyph->size.x > 0 && glyph->size.y > 0) {
                Rect((math::Round(pos) + shadow_shift) / viewport, glyph->size * scale / viewport, color, glyph->origin,
                     glyph->size);
            }
            pen += Vec2{shaped.x_advance, -shaped.y_advance} * scale;
        }
        return true;
    };
    constexpr f32 kShadowOffsetPx = 1.5f;
    constexpr f32 kShadowAlphaScale = 0.88f;
    if (shadowed && !emit_run({kShadowOffsetPx, kShadowOffsetPx}, {0.0f, 0.0f, 0.0f, label.rgba.w * kShadowAlphaScale}))
        return false;
    return emit_run({0.0f, 0.0f}, label.rgba);
}

bool Scene::Geometry(const sim::RenderFrameOutput& frame, Span<Texture> images) {
    batches.clear();
    vertices.clear();
    quad_vertices.clear();
    next_batch_order = 0u;

    // Separate static terrain layer (layer == 1, textured) for cached static GPU VB reuse.
    usize static_tri_count = 0u;
    u64 static_hash = 0u;
    if (!ScanStaticTriangles(frame.triangles, images, static_tri_count, static_hash)) return false;

    RebuildStaticCache(*this, frame.triangles, images, static_tri_count, static_hash);
    for (Batch sb : static_batches) {
        sb.order = next_batch_order++;
        batches.push_back(sb);
    }

    vertices.reserve((frame.triangles.size() - static_tri_count) * kTriangleVertexCount);
    quad_vertices.reserve(frame.quads.size() * core::kQuadVertexCount);
    AppendDynamicTriangles(*this, frame.triangles, images);
    for (const auto& quad : frame.quads) {
        BeginQuads(quad.layer, {}, quad.blend);
        Rect({quad.x, quad.y}, {quad.w, quad.h}, ApplyBlendColor(quad.rgba, quad.blend));
    }
    AppendImages(*this, frame.images, images);
    return true;
}

bool Capture(Device& device, const Texture& target, cstr path) {
    std::vector<byte> pixels;
    // A fade or a disabled display can produce an entirely black frame.
    const auto expected = static_cast<usize>(target.size.x) * target.size.y * 4u;
    return device.DownloadTextureRgba8(target.handle, pixels) && pixels.size() == expected &&
           SavePngRgba8(path, target.size.x, target.size.y, pixels);
}

} // namespace client::detail
