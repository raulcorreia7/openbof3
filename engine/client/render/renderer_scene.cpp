#include <engine/client/editor/platform.hpp>
#include <engine/client/render/visual_fx.hpp>
#include <engine/core/hash.hpp>
#include <engine/core/math/color.hpp>
#include <engine/core/memory/arena.hpp>
#include <engine/core/quad_geometry.hpp>

#include "renderer_internal.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <tuple>
#include <vector>

namespace client::internal {

namespace {

constexpr Vec2 kWhite{0.5f, 0.5f};

// Padding-free contiguous projection of static triangle fields for bulk hashing.
struct PackedStaticTri {
    u64 handle_key = 0u;
    Vec2 a{};
    Vec2 b{};
    Vec2 c{};
    Vec4 rgba{};
    Vec2 uv_a{};
    Vec2 uv_b{};
    Vec2 uv_c{};
    f32 z_a = 0.0f;
    f32 z_b = 0.0f;
    f32 z_c = 0.0f;
    u32 flags = 0u;
    Vec4 rgba_b{};
    Vec4 rgba_c{};
};

constexpr usize kPackedStaticTriBytes = 120u;
static_assert(sizeof(PackedStaticTri) == kPackedStaticTriBytes, "PackedStaticTri must have zero implicit padding");

void PackStaticTriangle(PackedStaticTri& out, rhi::TextureHandle handle, const sim::RenderTriangle& tri) noexcept {
    constexpr u32 kGenerationShift = 32u;
    constexpr u32 kFlagHasVertexColors = 1u;
    constexpr u32 kFlagDepthTest = 2u;
    constexpr u32 kFlagDepthWrite = 4u;
    constexpr u32 kFlagSolidFlash = 8u;
    constexpr u32 kFlagBlendShift = 4u;
    out.handle_key = static_cast<u64>(handle.index) | (static_cast<u64>(handle.generation) << kGenerationShift);
    out.a = tri.a;
    out.b = tri.b;
    out.c = tri.c;
    out.rgba = tri.rgba;
    out.uv_a = tri.uv_a;
    out.uv_b = tri.uv_b;
    out.uv_c = tri.uv_c;
    out.z_a = tri.z_a;
    out.z_b = tri.z_b;
    out.z_c = tri.z_c;
    out.flags = (tri.has_vertex_colors ? kFlagHasVertexColors : 0u) | (tri.depth_test ? kFlagDepthTest : 0u) |
                (tri.depth_write ? kFlagDepthWrite : 0u) | (tri.solid_flash ? kFlagSolidFlash : 0u) |
                (static_cast<u32>(tri.blend) << kFlagBlendShift);
    if (tri.has_vertex_colors) {
        out.rgba_b = tri.rgba_b;
        out.rgba_c = tri.rgba_c;
    } else {
        out.rgba_b = {};
        out.rgba_c = {};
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

struct StaticScanResult {
    usize count = 0u;
    u64 vertex_hash = 0u;
    u64 handle_hash = 0u;
};

[[nodiscard]] constexpr u64 MixHandleHash(u64 acc, TextureHandle handle) noexcept {
    constexpr u64 kPrime = 0x100000001b3ULL;
    return (acc ^ handle.Packed()) * kPrime;
}

bool ValidateStaticTrianglesFast(Span<const sim::RenderTriangle> triangles, Span<const Texture> images,
                                 usize& out_count, u64& out_handle_hash) noexcept {
    constexpr u64 kSeed = 0xcbf29ce484222325ULL;
    out_count = 0u;
    u64 handle_hash = kSeed;
    for (const auto& tri : triangles) {
        if (tri.texture > images.size()) return false;
        if (!IsStaticTerrain(tri)) continue;
        ++out_count;
        handle_hash = MixHandleHash(handle_hash, images[tri.texture - 1].handle);
    }
    out_handle_hash = out_count == 0u ? 0u : handle_hash;
    return true;
}

bool ScanStaticTriangles(Span<const sim::RenderTriangle> triangles, Span<const Texture> images,
                         StaticScanResult& out) noexcept {
    constexpr usize kBatchSize = 16u;
    constexpr u64 kStaticHashSeed = 0x9e3779b97f4a7c15ULL;
    constexpr u64 kHandleSeed = 0xcbf29ce484222325ULL;
    std::array<PackedStaticTri, kBatchSize> batch{};
    usize buffered = 0u;
    u64 hash = kStaticHashSeed;
    u64 handle_hash = kHandleSeed;
    const auto flush = [&]() noexcept {
        if (buffered == 0u) return;
        const u64 chunk = ankerl::unordered_dense::detail::hash_bytes(batch.data(), buffered * sizeof(PackedStaticTri));
        hash = ankerl::unordered_dense::detail::hash_impl::mix(hash ^ chunk, static_cast<u64>(buffered));
        buffered = 0u;
    };

    out.count = 0u;
    for (const auto& tri : triangles) {
        if (tri.texture > images.size()) return false;
        if (!IsStaticTerrain(tri)) continue;
        ++out.count;
        const TextureHandle h = images[tri.texture - 1].handle;
        handle_hash = MixHandleHash(handle_hash, h);
        PackStaticTriangle(batch[buffered++], h, tri);
        if (buffered == kBatchSize) flush();
    }
    flush();
    out.vertex_hash = out.count == 0u ? 0u : hash;
    out.handle_hash = out.count == 0u ? 0u : handle_hash;
    return true;
}

void RebuildStaticCache(Scene& scene, Span<const sim::RenderTriangle> triangles, Span<const Texture> images,
                        const StaticScanResult& scan) {
    if (scan.count == 0u) {
        scene.static_batches.clear();
        scene.static_vertices.clear();
        scene.cached_static_count = 0u;
        scene.cached_static_hash = 0u;
        scene.cached_static_handle_hash = 0u;
        scene.cached_static_generation = scene.static_geometry_generation;
        scene.static_vb_dirty = false;
        scene.static_geometry_dirty = false;
        return;
    }
    if (scan.count == scene.cached_static_count && scan.vertex_hash == scene.cached_static_hash) {
        scene.cached_static_handle_hash = scan.handle_hash;
        scene.cached_static_generation = scene.static_geometry_generation;
        scene.static_vb_dirty = false;
        scene.static_geometry_dirty = false;
        return;
    }
    scene.static_batches.clear();
    scene.static_vertices.clear();
    scene.static_vertices.reserve(scan.count * kTriangleVertexCount);
    for (const auto& tri : triangles) {
        if (!IsStaticTerrain(tri)) continue;
        const TextureHandle tex = images[tri.texture - 1].handle;
        if (scene.static_batches.empty() || !SameStaticBatch(scene.static_batches.back(), tex, tri)) {
            Batch sb{};
            sb.layer = 1;
            sb.image = tex;
            sb.start = scene.static_vertices.size();
            sb.use_static_vb = true;
            sb.blend = tri.blend;
            sb.depth_test = tri.depth_test;
            sb.depth_write = tri.depth_write;
            sb.solid_flash = tri.solid_flash;
            sb.use_nearest_sampler = static_cast<bool>(tex);
            sb.reorderable_opaque =
                IsReorderableOpaqueBatch(tri.blend, tri.depth_test, tri.depth_write, tri.solid_flash, false);
            scene.static_batches.push_back(sb);
        }
        PushTriangleVertices(scene.static_vertices, tri, true);
        scene.static_batches.back().count += kTriangleVertexCount;
    }
    scene.cached_static_count = scan.count;
    scene.cached_static_hash = scan.vertex_hash;
    scene.cached_static_handle_hash = scan.handle_hash;
    scene.cached_static_generation = scene.static_geometry_generation;
    scene.static_vb_dirty = true;
    scene.static_geometry_dirty = false;
}

void AppendDynamicTriangles(Scene& scene, Span<const sim::RenderTriangle> triangles, Span<const Texture> images) {
    for (const auto& tri : triangles) {
        if (IsStaticTerrain(tri)) continue;
        const bool textured = tri.texture != 0u;
        scene.Begin(SceneBeginDesc{
            .layer = static_cast<i32>(tri.layer),
            .image = textured ? images[tri.texture - 1].handle : TextureHandle{},
            .blend = tri.blend,
            .depth_test = tri.depth_test,
            .depth_write = tri.depth_write,
            .solid_flash = tri.solid_flash,
        });
        PushTriangleVertices(scene.vertices, tri, textured);
        scene.batches.back().count += kTriangleVertexCount;
    }
}

template <typename T, typename Less> void InsertionSortRange(core::MutSpan<T> items, Less less) noexcept {
    for (usize i = 1u; i < items.size(); ++i) {
        T key = items[i];
        usize j = i;
        while (j > 0u && less(key, items[j - 1u])) {
            items[j] = items[j - 1u];
            --j;
        }
        items[j] = key;
    }
}

template <typename T, typename Less>
void MergeRuns(Span<const T> src, core::MutSpan<T> dst, usize run_width, Less less) noexcept {
    const usize n = src.size();
    for (usize left = 0u; left < n; left += run_width * 2u) {
        const usize mid = std::min(left + run_width, n);
        const usize right = std::min(left + run_width * 2u, n);
        usize i = left;
        usize j = mid;
        usize k = left;
        while (i < mid && j < right) {
            dst[k++] = less(src[j], src[i]) ? src[j++] : src[i++];
        }
        while (i < mid) dst[k++] = src[i++];
        while (j < right) dst[k++] = src[j++];
    }
}

template <typename T, typename Less> void ScratchMergeSort(core::MutSpan<T> items, Less less) noexcept {
    const usize n = items.size();
    if (n <= 1u) return;
    constexpr usize kSmallRun = 16u;
    if (n <= kSmallRun) {
        InsertionSortRange(items, less);
        return;
    }
    core::ScratchGuard scratch = core::AcquireScratch();
    core::MutSpan<T> tmp = scratch.Arena().AllocSpanNoZero<T>(n);
    if (tmp.size() != n) {
        InsertionSortRange(items, less);
        return;
    }
    for (usize start = 0u; start < n; start += kSmallRun) {
        InsertionSortRange(items.subspan(start, std::min(kSmallRun, n - start)), less);
    }
    bool in_tmp = false;
    for (usize width = kSmallRun; width < n; width *= 2u) {
        if (!in_tmp) {
            MergeRuns(Span<const T>{items.data(), n}, tmp, width, less);
        } else {
            MergeRuns(Span<const T>{tmp.data(), n}, items, width, less);
        }
        in_tmp = !in_tmp;
    }
    if (in_tmp) {
        std::copy(tmp.begin(), tmp.end(), items.begin());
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
        if (CanPresentFullscreen(images.size(), image)) {
            const auto fullscreen = core::FullscreenTriangle();
            Batch b{};
            b.layer = static_cast<i32>(image.layer);
            b.image = images[i].handle;
            b.start = scene.vertices.size();
            b.count = fullscreen.size();
            b.present_image = true;
            b.order = scene.next_batch_order++;
            b.viewport_rect = Vec4{image.x, image.y, image.w, image.h};
            scene.batches.push_back(b);
            for (const auto& v : fullscreen) {
                scene.vertices.push_back({Vec3{v.x, v.y, 0.0f}, Vec2{v.u, v.v}, Vec4{1.0f}});
            }
        } else {
            scene.BeginQuads(static_cast<i32>(image.layer), images[i].handle);
            scene.Rect({image.x, image.y}, {image.w, image.h}, Vec4{1.0f}, {}, {image.width, image.height});
        }
    }
}

} // namespace

void Scene::Begin(const SceneBeginDesc& desc) {
    const bool use_nearest = static_cast<bool>(desc.image);
    const usize start = desc.indexed_quads ? quad_vertices.size() : vertices.size();
    Batch candidate{};
    candidate.layer = desc.layer;
    candidate.image = desc.image;
    candidate.brightmap = desc.brightmap;
    candidate.start = start;
    candidate.count = 0u;
    candidate.indexed_quads = desc.indexed_quads;
    candidate.blend = desc.blend;
    candidate.depth_test = desc.depth_test;
    candidate.depth_write = desc.depth_write;
    candidate.solid_flash = desc.solid_flash;
    candidate.use_nearest_sampler = use_nearest;
    candidate.has_scissor = desc.has_scissor;
    candidate.scissor = desc.scissor;
    candidate.reorderable_opaque =
        IsReorderableOpaqueBatch(desc.blend, desc.depth_test, desc.depth_write, desc.solid_flash, false);
    if (!batches.empty() && CanMergeAdjacentBatches(batches.back(), candidate)) {
        return;
    }
    candidate.order = next_batch_order++;
    batches.push_back(candidate);
}

void Scene::BeginQuads(i32 layer, TextureHandle image, sim::BlendMode blend, bool has_scissor, ScissorRect scissor) {
    Begin(SceneBeginDesc{
        .layer = layer,
        .image = image,
        .blend = blend,
        .indexed_quads = true,
        .has_scissor = has_scissor,
        .scissor = scissor,
    });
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
    const FontMetrics fm = atlas.shaper.Metrics();
    const f32 ascent_px = fm.ascent > 0.0f ? fm.ascent : (0.85f * static_cast<f32>(kFontSize));
    const Vec2 origin{label.x * viewport.x, label.y * viewport.y + ascent_px * scale};
    BeginQuads(static_cast<i32>(label.layer));
    const bool shadowed = std::max({label.rgba.x, label.rgba.y, label.rgba.z}) > 0.35f;
    const auto emit_run = [&](Vec2 shadow_shift, Vec4 color) {
        Vec2 pen = origin;
        for (const auto& shaped : run.glyphs) {
            const auto glyph = atlas.Find(shaped.glyph_id, shaped.font_index);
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
    const f32 shadow_px = std::max(1.0f, std::round(scale));
    constexpr f32 kShadowAlphaScale = 0.88f;
    if (shadowed && !emit_run({shadow_px, shadow_px}, {0.0f, 0.0f, 0.0f, label.rgba.w * kShadowAlphaScale}))
        return false;
    return emit_run({0.0f, 0.0f}, label.rgba);
}

bool Scene::Geometry(const sim::RenderFrameOutput& frame, Span<Texture> images) {
    batches.clear();
    vertices.clear();
    quad_vertices.clear();
    next_batch_order = 0u;

    usize static_tri_count = 0u;
    const bool can_skip_hash =
        !static_geometry_dirty && cached_static_generation == static_geometry_generation && cached_static_count > 0u;
    bool reused_static_fast = false;
    if (can_skip_hash) {
        u64 fast_handle_hash = 0u;
        if (!ValidateStaticTrianglesFast(frame.triangles, images, static_tri_count, fast_handle_hash)) return false;
        if (static_tri_count == cached_static_count && fast_handle_hash == cached_static_handle_hash) {
            static_vb_dirty = false;
            ++static_hash_skips;
            reused_static_fast = true;
        }
    }
    if (!reused_static_fast) {
        StaticScanResult scan{};
        if (!ScanStaticTriangles(frame.triangles, images, scan)) return false;
        static_tri_count = scan.count;
        RebuildStaticCache(*this, frame.triangles, images, scan);
    }
    for (Batch sb : static_batches) {
        sb.order = next_batch_order++;
        batches.push_back(sb);
    }

    vertices.reserve((frame.triangles.size() - static_tri_count) * kTriangleVertexCount);
    quad_vertices.reserve(frame.quads.size() * core::kQuadVertexCount);
    AppendDynamicTriangles(*this, frame.triangles, images);
    for (const auto& quad : frame.quads) {
        BeginQuads(static_cast<i32>(quad.layer), {}, quad.blend);
        Rect({quad.x, quad.y}, {quad.w, quad.h}, ApplyBlendColor(quad.rgba, quad.blend));
    }
    AppendImages(*this, frame.images, images);
    return true;
}

void Scene::AppendFxGeometry(const VisualFxSystem& fx, WeatherParticlePool& pool, UVec2 viewport,
                             const WorldLightingState* lighting) {
    local_lights = {};
    const f32 view_w = static_cast<f32>(std::max(1u, viewport.x));
    const f32 view_h = static_cast<f32>(std::max(1u, viewport.y));
    const f32 inv_w = 1.0f / view_w;
    const f32 inv_h = 1.0f / view_h;

    for (const LocalLightSlot& light : fx.LocalLights()) {
        if (!light.active || local_lights.count >= kSceneMaxLocalLights) continue;
        const usize slot = local_lights.count++;
        local_lights.pos_radius[slot] = Vec4{light.position.x, light.position.y, light.position.z, light.radius};
        local_lights.color_intensity[slot] =
            Vec4{light.linear_color.x, light.linear_color.y, light.linear_color.z, light.intensity};
    }
    if (local_lights.count < kSceneMaxLocalLights && pool.HasActiveLights()) {
        std::array<ParticleLight, kMaxWeatherParticleLights> plights{};
        const usize pcount = pool.FillParticleLights(plights, view_w);
        for (usize i = 0u; i < pcount && local_lights.count < kSceneMaxLocalLights; ++i) {
            const Vec3 srgb = UnpackRgb24(plights[i].color_rgb);
            const usize slot = local_lights.count++;
            local_lights.pos_radius[slot] = Vec4{plights[i].x, plights[i].y, plights[i].view_z, plights[i].radius};
            local_lights.color_intensity[slot] = Vec4{core::SrgbToLinear(srgb.x), core::SrgbToLinear(srgb.y),
                                                      core::SrgbToLinear(srgb.z), plights[i].intensity};
        }
    }

    constexpr f32 kShadowYAspect = 0.45f;
    constexpr f32 kMaxShadowAlpha = 0.52f;
    constexpr f32 kCastBaseWidthRatio = 0.72f;
    constexpr f32 kCastTipWidthRatio = 0.45f;
    constexpr f32 kMinShadowOpacity = 0.01f;
    const auto emit_cast_quad = [&](Vec2 foot_px, f32 radius_px, Vec2 dir_2d, f32 length_px, Vec4 color) {
        const Vec2 perp{-dir_2d.y, dir_2d.x};
        const Vec2 base_l = foot_px - perp * (radius_px * kCastBaseWidthRatio);
        const Vec2 base_r = foot_px + perp * (radius_px * kCastBaseWidthRatio);
        const Vec2 tip_c = foot_px + dir_2d * length_px;
        const Vec2 tip_l = tip_c - perp * (radius_px * kCastTipWidthRatio);
        const Vec2 tip_r = tip_c + perp * (radius_px * kCastTipWidthRatio);
        BeginQuads(1, {}, sim::BlendMode::Alpha);
        quad_vertices.push_back({Vec3{base_l.x * inv_w, base_l.y * inv_h, 0.0f}, kWhite, color});
        quad_vertices.push_back({Vec3{base_r.x * inv_w, base_r.y * inv_h, 0.0f}, kWhite, color});
        quad_vertices.push_back({Vec3{tip_r.x * inv_w, tip_r.y * inv_h, 0.0f}, kWhite, color});
        quad_vertices.push_back({Vec3{tip_l.x * inv_w, tip_l.y * inv_h, 0.0f}, kWhite, color});
        batches.back().count += core::kQuadVertexCount;
    };

    for (const ShadowCasterDesc& caster : fx.ShadowCasters()) {
        if (!caster.active || caster.radius <= 0.0f) continue;
        const Vec2 foot_px{caster.foot_pos.x, caster.foot_pos.y};
        const f32 caster_opacity = std::clamp(caster.opacity, 0.0f, 1.0f);
        if (lighting != nullptr && lighting->shadows_enabled) {
            const f32 height_px = caster.height > 0.0f ? caster.height : caster.radius * 2.0f;
            const CharacterShadowProjection proj = SolveCharacterShadow(foot_px, caster.radius, height_px, *lighting);
            if (proj.contact_opacity > kMinShadowOpacity) {
                const f32 rx = caster.radius * inv_w;
                const f32 ry = caster.radius * kShadowYAspect * inv_h;
                BeginQuads(1, {}, sim::BlendMode::Alpha);
                Rect(Vec2{foot_px.x * inv_w - rx, foot_px.y * inv_h - ry}, Vec2{rx * 2.0f, ry * 2.0f},
                     Vec4{proj.shadow_tint, proj.contact_opacity * caster_opacity});
            }
            if (proj.cast_opacity > kMinShadowOpacity && proj.cast_length_px > 1.0f) {
                emit_cast_quad(foot_px, caster.radius, proj.cast_dir_2d, proj.cast_length_px,
                               Vec4{proj.shadow_tint, proj.cast_opacity * caster_opacity});
            }
            if (proj.has_secondary && proj.secondary_opacity > kMinShadowOpacity && proj.secondary_length_px > 1.0f) {
                emit_cast_quad(foot_px, caster.radius, proj.secondary_dir_2d, proj.secondary_length_px,
                               Vec4{proj.shadow_tint, proj.secondary_opacity * caster_opacity});
            }
            continue;
        }
        const f32 rx = caster.radius * inv_w;
        const f32 ry = caster.radius * kShadowYAspect * inv_h;
        const f32 cx = foot_px.x * inv_w;
        const f32 cy = foot_px.y * inv_h;
        const f32 alpha = caster_opacity * kMaxShadowAlpha;
        BeginQuads(1, {}, sim::BlendMode::Alpha);
        Rect(Vec2{cx - rx, cy - ry}, Vec2{rx * 2.0f, ry * 2.0f}, Vec4{0.0f, 0.0f, 0.0f, alpha});
    }

    if (pool.ActiveCount() == 0u) return;
    const usize max_verts = pool.ActiveCount() * kVerticesPerWeatherParticle;
    core::ScratchGuard scratch = core::AcquireScratch();
    core::MutSpan<WeatherParticleVertex> pverts = scratch.Arena().AllocSpanNoZero<WeatherParticleVertex>(max_verts);
    if (pverts.size() < kVerticesPerWeatherParticle) return;
    const usize written = pool.FillParticleVertices(pverts, view_w, view_h);
    constexpr i32 kParticleLayer = 6;
    constexpr Vec3 kParticleNormal{0.0f, 0.0f, 1.0f};
    for (usize i = 0u; i + core::kQuadVertexCount <= written; i += core::kQuadVertexCount) {
        const WeatherParticleVertex& v0 = pverts[i];
        const sim::BlendMode blend = v0.emissive > 0.25f ? sim::BlendMode::Additive : sim::BlendMode::Alpha;
        BeginQuads(kParticleLayer, {}, blend);
        for (usize c = 0u; c < core::kQuadVertexCount; ++c) {
            const WeatherParticleVertex& pv = pverts[i + c];
            quad_vertices.push_back(
                Vertex{Vec3{pv.x * inv_w, pv.y * inv_h, 0.0f}, kWhite, Vec4{pv.r, pv.g, pv.b, pv.a}, kParticleNormal});
        }
        batches.back().count += core::kQuadVertexCount;
    }
}

void SortSceneBatches(Scene& scene) {
    // Preserve full 32-bit signed (layer, suborder, stable submission order) using zero-heap ScratchMergeSort.
    ScratchMergeSort(core::MutSpan<Batch>{scene.batches},
                     [](const Batch& a, const Batch& b) noexcept { return a.layer < b.layer; });

    // Reorder ONLY maximal contiguous explicitly reorderable opaque runs within each layer.
    // Translucent, fade, and UI draws act as strict ordering barriers.
    usize i = 0u;
    while (i < scene.batches.size()) {
        if (!scene.batches[i].reorderable_opaque) {
            ++i;
            continue;
        }
        const i32 layer = scene.batches[i].layer;
        usize j = i + 1u;
        while (j < scene.batches.size() && scene.batches[j].layer == layer && scene.batches[j].reorderable_opaque) {
            ++j;
        }
        if (j - i > 1u) {
            ScratchMergeSort(core::MutSpan<Batch>{scene.batches.data() + i, j - i},
                             [](const Batch& a, const Batch& b) noexcept {
                                 return std::tuple{a.suborder,       !a.use_static_vb,     a.blend,
                                                   a.image.Packed(), a.brightmap.Packed(), a.order} <
                                        std::tuple{b.suborder,       !b.use_static_vb,     b.blend,
                                                   b.image.Packed(), b.brightmap.Packed(), b.order};
                             });
        }
        i = j;
    }
}

void MergeAdjacentCompatibleBatches(Scene& scene) {
    if (scene.batches.size() < 2u) return;
    usize write_idx = 0u;
    for (usize read_idx = 1u; read_idx < scene.batches.size(); ++read_idx) {
        Batch& dst = scene.batches[write_idx];
        const Batch& src = scene.batches[read_idx];
        if (CanMergeAdjacentBatches(dst, src)) {
            dst.count += src.count;
        } else {
            ++write_idx;
            if (write_idx != read_idx) {
                scene.batches[write_idx] = src;
            }
        }
    }
    scene.batches.resize(write_idx + 1u);
}

bool Capture(Device& device, const Texture& target, cstr path) {
    std::vector<byte> pixels;
    constexpr usize kRgbaBytesPerPixel = 4u;
    const auto expected = static_cast<usize>(target.size.x) * target.size.y * kRgbaBytesPerPixel;
    return device.DownloadTextureRgba8(target.handle, pixels) && pixels.size() == expected &&
           SavePngRgba8(path, target.size.x, target.size.y, pixels);
}

} // namespace client::internal
