#include "render_scratch.hpp"

#include "host_internal.hpp"

#include <limits>

namespace bof3::scene {
namespace {

constexpr u64 kFnvOffsetBasis = 14695981039346656037ULL;
constexpr u64 kFnvPrime = 1099511628211ULL;
constexpr u32 kModelActiveBitShift = 32u;
constexpr usize kRgbaBytesPerPixel = 4u;
constexpr u64 kModelTexBaseId = 0x200000ULL;
constexpr u64 kPlacementTexBaseId = 0x500000ULL;
constexpr u32 kAreaModelTexShift = 16u;
constexpr usize kInitialScratchQuads = 256u;
constexpr usize kInitialScratchLabels = 128u;
constexpr usize kInitialScratchBatches = 32u;
constexpr usize kInitialScratchSlots = 1024u;
constexpr usize kInitialEmitterVerts = 1024u;
constexpr usize kInitialEmitterIndices = 1536u;

[[nodiscard]] ByteSpan ImageBytes(const sim::RenderImage& img) noexcept {
    return img.view.empty() ? ByteSpan{img.rgba.data(), img.rgba.size()} : img.view;
}

[[nodiscard]] bool ValidImage(const sim::RenderImage& img) noexcept {
    const ByteSpan span = ImageBytes(img);
    return img.width > 0u && img.height > 0u &&
           span.size() == usize{img.width} * usize{img.height} * kRgbaBytesPerPixel;
}

[[nodiscard]] u64 StampAreaBuffer(u32 area_index, u32 w, u32 h, ByteSpan bytes) noexcept {
    u64 hash = kFnvOffsetBasis;
    const auto mix = [&](u64 v) noexcept {
        hash ^= v;
        hash *= kFnvPrime;
    };
    mix(u64{area_index});
    mix((u64{w} << kModelActiveBitShift) | u64{h});
    mix(static_cast<u64>(reinterpret_cast<uptr>(bytes.data())));
    mix(static_cast<u64>(bytes.size()));
    return hash == 0u ? 1u : hash;
}

} // namespace

void RenderScratch::PreReserve() {
    uploaded_stamps.reserve(kInitialScratchLabels);
    quads.reserve(kInitialScratchQuads);
    tris.reserve(kInitialScratchLabels);
    labels.reserve(kInitialScratchLabels);
    sprites.reserve(kInitialScratchQuads);
    batches.reserve(kInitialScratchBatches);
    batch_lookup.reserve(kInitialScratchBatches);
    meshes.reserve(kInitialScratchBatches);
    slot_remap.reserve(kInitialScratchSlots);
    patched_grid.reserve(kInitialScratchSlots);
    patched_heights.reserve(kInitialScratchSlots);
    emitter_verts.reserve(kInitialEmitterVerts);
    emitter_indices.reserve(kInitialEmitterIndices);
    emitter_draws.reserve(kInitialScratchBatches);
    chrome.quads.reserve(kInitialScratchQuads);
    chrome.labels.reserve(kInitialScratchLabels);
    chrome.sprites.reserve(kInitialScratchLabels);
    ui_batch.quads.reserve(kInitialScratchQuads);
    ui_batch.labels.reserve(kInitialScratchLabels);
    ui_batch.sprites.reserve(kInitialScratchQuads);
}

void RenderScratch::ResetBatches() noexcept {
    for (usize i = 0u; i < active_batch_count; ++i) {
        batches[i].vertices.clear();
        batches[i].indices.clear();
    }
    active_batch_count = 0u;
    last_batch_idx = 0u;
    batch_lookup.clear();
}

void RenderScratch::ClearTextureCache() noexcept {
    uploaded_stamps.clear();
    uploaded_services_host = nullptr;
    uploaded_area_ptr = nullptr;
    uploaded_area_index = std::numeric_limits<u32>::max();
    uploaded_content_ptr = nullptr;
    uploaded_sprites_size = 0u;
}

void RenderScratch::ReleaseRetainedMeshes(const sdk::HostServiceTable* services) noexcept {
    anim_cache.Clear();
    if (services != nullptr && services->host == retained.services_host && sdk::SupportsRender(services) &&
        services->render->destroy_mesh != nullptr) {
        for (const u64 handle : retained.mesh_handles) {
            if (handle != 0u) services->render->destroy_mesh(services->host, handle);
        }
    }
    retained.mesh_handles.clear();
    retained.draws.clear();
    retained.is_animated_slot.clear();
    retained.animated_cell_indices.clear();
    retained.animated_geom_indices.clear();
    retained.patched_grid.clear();
    retained.patched_heights.clear();
    retained.services_host = nullptr;
    retained.area_ptr = nullptr;
    retained.area_index = std::numeric_limits<u32>::max();
    retained.patch_sig = 0u;
    retained.model_sig = 0u;
    retained.static_geometry_count = 0u;
    retained.static_model_count = 0u;
    retained.valid = false;
}

MeshBatch& RenderScratch::AcquireBatch(u64 texture_id, u32 layer, u8 blend, bool depth_write) {
    if (last_batch_idx < active_batch_count) {
        auto& cached = batches[last_batch_idx];
        if (cached.texture_id == texture_id && cached.layer == layer && cached.blend == blend &&
            cached.depth_write == depth_write) {
            return cached;
        }
    }
    const BatchKey key{texture_id, layer, blend, depth_write};
    if (const auto it = batch_lookup.find(key); it != batch_lookup.end()) {
        last_batch_idx = it->second;
        return batches[it->second];
    }
    usize idx = active_batch_count;
    if (active_batch_count < batches.size()) {
        auto& batch = batches[active_batch_count++];
        batch.texture_id = texture_id;
        batch.layer = layer;
        batch.blend = blend;
        batch.depth_write = depth_write;
        batch.vertices.clear();
        batch.indices.clear();
    } else {
        batches.push_back(MeshBatch{texture_id, layer, blend, depth_write, {}, {}});
        idx = batches.size() - 1u;
        active_batch_count = batches.size();
    }
    batch_lookup.emplace(key, idx);
    last_batch_idx = idx;
    return batches[idx];
}

void UploadAreaTextures(const sdk::HostServiceTable* services, const GameContent* content, const FieldMap& area,
                        u32 area_index, RenderScratch& scratch) {
    const usize sprite_count = content != nullptr ? content->sprites.size() : 0u;
    if (scratch.uploaded_services_host == services->host && scratch.uploaded_area_ptr == &area &&
        scratch.uploaded_area_index == area_index && scratch.uploaded_content_ptr == content &&
        scratch.uploaded_sprites_size == sprite_count) {
        return;
    }
    auto& cache = scratch.uploaded_stamps;
    if (area.atlas_width > 0u && area.atlas_height > 0u) {
        const ByteSpan atlas_bytes{area.atlas.data(), area.atlas.size()};
        UploadRawCached(services, cache, kAtlasTexBaseId, area.atlas_width, area.atlas_height, atlas_bytes,
                        StampAreaBuffer(area_index, area.atlas_width, area.atlas_height, atlas_bytes));
    }
    for (usize i = 0u; i < area.model_textures.size(); ++i) {
        const auto& mt = area.model_textures[i];
        if (!ValidImage(mt)) continue;
        const ByteSpan mt_bytes = ImageBytes(mt);
        UploadRawCached(services, cache, kModelTexBaseId + i, mt.width, mt.height, mt_bytes,
                        StampAreaBuffer(area_index, mt.width, mt.height, mt_bytes));
    }
    if (content != nullptr &&
        (scratch.uploaded_services_host != services->host || scratch.uploaded_content_ptr != content ||
         scratch.uploaded_sprites_size != sprite_count)) {
        for (usize i = 0u; i < content->sprites.size(); ++i) {
            UploadEnemyImageCached(services, cache, kSpriteTexBaseId + i, content->sprites[i]);
        }
    }
    for (const auto& p : area.placements) {
        const u64 tid = kPlacementTexBaseId + (u64{area_index} << kAreaModelTexShift) + p.id;
        UploadEnemyImageCached(services, cache, tid, p.image);
    }
    scratch.uploaded_services_host = services->host;
    scratch.uploaded_area_ptr = &area;
    scratch.uploaded_area_index = area_index;
    scratch.uploaded_content_ptr = content;
    scratch.uploaded_sprites_size = sprite_count;
}

} // namespace bof3::scene
