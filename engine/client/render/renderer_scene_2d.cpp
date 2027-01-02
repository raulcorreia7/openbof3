#include <engine/core/hash.hpp>
#include <engine/core/memory/arena.hpp>
#include <engine/core/quad_geometry.hpp>

#include "renderer_scene_state.hpp"

#include <algorithm>
#include <array>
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
    constexpr u32 kFlagVertexColors = 1u;
    constexpr u32 kFlagDepthTest = 2u;
    constexpr u32 kFlagDepthWrite = 4u;
    constexpr u32 kFlagSolidFlash = 8u;
    constexpr u32 kFlagBlendShift = 4u;
    out.flags = (tri.has_vertex_colors ? kFlagVertexColors : 0u) | (tri.depth_test ? kFlagDepthTest : 0u) |
                (tri.depth_write ? kFlagDepthWrite : 0u) | (tri.solid_flash ? kFlagSolidFlash : 0u) |
                (static_cast<u32>(tri.blend) << kFlagBlendShift);
    out.rgba_b = tri.has_vertex_colors ? tri.rgba_b : Vec4{};
    out.rgba_c = tri.has_vertex_colors ? tri.rgba_c : Vec4{};
}

[[nodiscard]] constexpr bool IsStaticTerrain(const sim::RenderTriangle& tri) noexcept {
    return tri.layer == 1u && tri.texture != 0u;
}

[[nodiscard]] bool SameStaticBatch(const Batch& batch, const Texture& img, const sim::RenderTriangle& tri) noexcept {
    return batch.image == img.handle && batch.use_repeat_sampler == img.repeat && batch.blend == tri.blend &&
           batch.depth_test == tri.depth_test && batch.depth_write == tri.depth_write &&
           batch.solid_flash == tri.solid_flash;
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

constexpr u64 kFnv1aPrime = 0x100000001b3ULL;
constexpr u64 kFnv1aOffsetBasis = 0xcbf29ce484222325ULL;
constexpr u64 kStaticHashSeed = 0x9e3779b97f4a7c15ULL;

[[nodiscard]] constexpr u64 MixHandleHash(u64 acc, TextureHandle handle) noexcept {
    return (acc ^ handle.Packed()) * kFnv1aPrime;
}

bool ValidateStaticTrianglesFast(Span<const sim::RenderTriangle> triangles, Span<const Texture> images,
                                 usize& out_count, u64& out_handle_hash) noexcept {
    out_count = 0u;
    u64 handle_hash = kFnv1aOffsetBasis;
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
    std::array<PackedStaticTri, kBatchSize> batch{};
    usize buffered = 0u;
    u64 hash = kStaticHashSeed;
    u64 handle_hash = kFnv1aOffsetBasis;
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
        const Texture& img = images[tri.texture - 1];
        const TextureHandle tex = img.handle;
        if (scene.static_batches.empty() || !SameStaticBatch(scene.static_batches.back(), img, tri)) {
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
            sb.use_repeat_sampler = img.repeat;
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
        const Texture* img = textured ? &images[tri.texture - 1] : nullptr;
        const Opt<bool> use_nearest =
            img != nullptr ? Opt<bool>{(tri.blend == sim::BlendMode::PremultipliedAlpha) ? img->pixel_art : true}
                           : std::nullopt;
        scene.Begin(SceneBeginDesc{
            .layer = static_cast<i32>(tri.layer),
            .image = img != nullptr ? img->handle : TextureHandle{},
            .blend = tri.blend,
            .depth_test = tri.depth_test,
            .depth_write = tri.depth_write,
            .solid_flash = tri.solid_flash,
            .use_nearest_sampler = use_nearest,
            .use_repeat_sampler = img != nullptr && img->repeat,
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
        while (i < mid && j < right) dst[k++] = less(src[j], src[i]) ? src[j++] : src[i++];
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
    if (in_tmp) std::copy(tmp.begin(), tmp.end(), items.begin());
}

[[nodiscard]] bool CanPresentFullscreen(usize image_count, const sim::RenderImage& image) noexcept {
    return image_count == 1u && image.w > 0 && image.h > 0 && image.x >= 0.0f && image.y >= 0.0f &&
           image.x + image.w <= 1.0f && image.y + image.h <= 1.0f;
}

void AppendImages(Scene& scene, Span<const sim::RenderImage> frame_images, Span<const Texture> images) {
    for (usize i = 0u; i < images.size(); ++i) {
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
            const bool use_nearest = image.pixel_art || static_cast<i32>(image.layer) < kUiOverlayMinLayer;
            scene.BeginQuads(static_cast<i32>(image.layer), images[i].handle, sim::BlendMode::Alpha, false, {},
                             use_nearest, image.repeat);
            scene.Rect({image.x, image.y}, {image.w, image.h}, Vec4{1.0f}, {}, {image.width, image.height});
        }
    }
}

constexpr f32 kUiAdditiveFlashMinArea = 0.20f;
constexpr f32 kUiAdditiveFlashModernScale = 0.65f;
constexpr f32 kUiAdditiveFlashReducedScale = 0.18f;

[[nodiscard]] constexpr Vec4 AttenuateUiAdditiveQuad(const sim::RenderQuad2D& quad, bool attenuate_modern,
                                                     bool flash_reduction) noexcept {
    if (quad.blend != sim::BlendMode::Additive) return quad.rgba;
    if (quad.w * quad.h < kUiAdditiveFlashMinArea) return quad.rgba;
    f32 scale = 1.0f;
    if (flash_reduction) {
        scale = kUiAdditiveFlashReducedScale;
    } else if (attenuate_modern) {
        scale = kUiAdditiveFlashModernScale;
    }
    if (scale >= 1.0f) return quad.rgba;
    return Vec4{quad.rgba.x * scale, quad.rgba.y * scale, quad.rgba.z * scale, quad.rgba.w * scale};
}

} // namespace

void Scene::Begin(const SceneBeginDesc& desc, usize emitted) {
    Batch candidate{};
    candidate.layer = desc.layer;
    candidate.image = desc.image;
    candidate.brightmap = desc.brightmap;
    candidate.start = (desc.indexed_quads ? quad_vertices.size() : vertices.size()) - emitted;
    candidate.count = emitted;
    candidate.indexed_quads = desc.indexed_quads;
    candidate.blend = desc.blend;
    candidate.depth_test = desc.depth_test;
    candidate.depth_write = desc.depth_write;
    candidate.solid_flash = desc.solid_flash;
    candidate.use_nearest_sampler = desc.use_nearest_sampler.value_or(static_cast<bool>(desc.image));
    candidate.use_repeat_sampler = desc.use_repeat_sampler;
    candidate.has_scissor = desc.has_scissor;
    candidate.scissor = desc.scissor;
    candidate.source_world_mesh = desc.source_world_mesh;
    candidate.reorderable_opaque =
        IsReorderableOpaqueBatch(desc.blend, desc.depth_test, desc.depth_write, desc.solid_flash, false);
    if (!batches.empty() && CanMergeAdjacentBatches(batches.back(), candidate)) {
        batches.back().count += emitted;
        return;
    }
    candidate.order = next_batch_order++;
    batches.push_back(candidate);
}

void Scene::BeginQuads(i32 layer, TextureHandle image, sim::BlendMode blend, bool has_scissor, ScissorRect scissor,
                       Opt<bool> use_nearest, bool use_repeat) {
    Begin(SceneBeginDesc{
        .layer = layer,
        .image = image,
        .blend = blend,
        .indexed_quads = true,
        .has_scissor = has_scissor,
        .scissor = scissor,
        .use_nearest_sampler = use_nearest,
        .use_repeat_sampler = use_repeat,
    });
}

void Scene::Rect(Vec2 pos, Vec2 size, Vec4 color, Vec2 texel, Vec2 extent, f32 depth) {
    quad_vertices.push_back({Vec3{pos, depth}, texel, color});
    quad_vertices.push_back({Vec3{pos + Vec2{size.x, 0.0f}, depth}, texel + Vec2{extent.x, 0.0f}, color});
    quad_vertices.push_back({Vec3{pos + size, depth}, texel + extent, color});
    quad_vertices.push_back({Vec3{pos + Vec2{0.0f, size.y}, depth}, texel + Vec2{0.0f, extent.y}, color});
    batches.back().count += core::kQuadVertexCount;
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
        const Vec4 rgba = AttenuateUiAdditiveQuad(quad, attenuate_ui_flashes, flash_reduction);
        BeginQuads(static_cast<i32>(quad.layer), {}, quad.blend);
        Rect({quad.x, quad.y}, {quad.w, quad.h}, ApplyBlendColor(rgba, quad.blend), {0.5f, 0.5f}, {}, quad.depth);
    }
    AppendImages(*this, frame.images, images);
    return true;
}

void SortSceneBatches(Scene& scene) {
    ScratchMergeSort(core::MutSpan<Batch>{scene.batches}, [](const Batch& a, const Batch& b) noexcept {
        if (a.layer != b.layer) return a.layer < b.layer;
        const bool a_shadow = (a.suborder & kSuborderShadowBit) != 0;
        const bool b_shadow = (b.suborder & kSuborderShadowBit) != 0;
        return !a_shadow && b_shadow;
    });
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
        if (dst.suborder == src.suborder && CanMergeAdjacentBatches(dst, src)) {
            dst.count += src.count;
        } else {
            ++write_idx;
            if (write_idx != read_idx) scene.batches[write_idx] = src;
        }
    }
    scene.batches.resize(write_idx + 1u);
}

} // namespace client::internal
