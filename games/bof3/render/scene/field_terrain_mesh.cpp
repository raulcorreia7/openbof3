#include <bof3/assets/schema/map_geometry.hpp>

#include "host_internal.hpp"
#include "render_scratch.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <numeric>

namespace bof3::scene {

[[nodiscard]] f32 SampleVisualTerrainHeight(const FieldMap& area, const RenderScratch& scratch, Vec2 pos) noexcept;

namespace {

constexpr u64 kFnvOffsetBasis = 14695981039346656037ULL;
constexpr u64 kFnvPrime = 1099511628211ULL;
constexpr u32 kModelActiveBitShift = 32u;
constexpr u32 kTilePixels = 16u;
constexpr u8 kTileBlendSemiMask = 1u;
constexpr u8 kTileBlendAbrShift = 1u;
constexpr u8 kTileBlendAbrMask = 3u;
constexpr u8 kFacingMask = 7u;
constexpr u8 kWaterCellCodeMask = 0xF0u;
constexpr u8 kWaterCellCodeValue = 0x40u;
constexpr u32 kWaterTerrainLayer = 0u;
constexpr u32 kOpaqueTerrainLayer = 1u;
constexpr u32 kOpaqueModelLayer = 2u;
constexpr u32 kSemiLayer = 3u;
constexpr u64 kModelTexBaseId = 0x200000ULL;
constexpr u64 kRetainedTerrainDrawIdTag = 1ULL << 62u;
constexpr u64 kDynamicTerrainDrawIdTag = 1ULL << 61u;
constexpr u64 kDrawIdPayloadMask = (1ULL << 60u) - 1ULL;
constexpr usize kCornerBL = 2u;
constexpr usize kCornerBR = 3u;
constexpr f32 kFacingOctantRad = math::kPi * 0.25f;
constexpr Vec3 kModelLightDir{0.35f, 0.85f, 0.40f};
constexpr f32 kModelAmbient = 0.55f;
constexpr f32 kModelDiffuse = 0.45f;
constexpr sdk::ColorRGBA kWhiteColor{1.0f, 1.0f, 1.0f, 1.0f};
constexpr u8 kAbrQuarterAdditive = 3u;
constexpr u32 kQuadIndexLast = 3u;
constexpr usize kInitialDrawMetaReserve = 256u;

[[nodiscard]] char ToLowerAscii(char c) noexcept {
    return (c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : c;
}

[[nodiscard]] bool ContainsCaseInsensitive(StrView haystack, StrView needle) noexcept {
    if (needle.empty() || haystack.size() < needle.size()) return false;
    const usize limit = haystack.size() - needle.size();
    for (usize i = 0u; i <= limit; ++i) {
        bool match = true;
        for (usize j = 0u; j < needle.size(); ++j) {
            if (ToLowerAscii(haystack[i + j]) != ToLowerAscii(needle[j])) {
                match = false;
                break;
            }
        }
        if (match) return true;
    }
    return false;
}

[[nodiscard]] bool ClassifyInteriorArea(const FieldMap& area, u32 area_index) noexcept {
    if (area_index == kDaunaMineAreaId || IsDevRoomArea(static_cast<u16>(area_index))) return true;
    constexpr std::array<StrView, 24> kInteriorKeywords{{
        "mine",  "cave", "house", "inn",     "shop",   "tower",    "castle", "dungeon",
        "room",  "hall", "plant", "factory", "lab",    "crypt",    "shrine", "temple",
        "cabin", "tent", "jail",  "sewer",   "tunnel", "interior", "magma",  "furnace",
    }};
    return std::ranges::any_of(kInteriorKeywords, [&](const StrView kw) noexcept {
        return ContainsCaseInsensitive(area.area_id, kw) || ContainsCaseInsensitive(area.display_name, kw);
    });
}

constexpr std::array<f32, 8> kFacingAnglesRad{{
    3.0f * kFacingOctantRad,
    4.0f * kFacingOctantRad,
    5.0f * kFacingOctantRad,
    6.0f * kFacingOctantRad,
    7.0f * kFacingOctantRad,
    0.0f,
    kFacingOctantRad,
    2.0f * kFacingOctantRad,
}};

constexpr std::array<f32, 16> kIdentityTransform{{
    1.0f,
    0.0f,
    0.0f,
    0.0f,
    0.0f,
    1.0f,
    0.0f,
    0.0f,
    0.0f,
    0.0f,
    1.0f,
    0.0f,
    0.0f,
    0.0f,
    0.0f,
    1.0f,
}};

[[nodiscard]] u8 BlendFromAbr(bool semi, u8 abr) noexcept {
    if (!semi) return sdk::kBlendAlpha;
    switch (abr & kTileBlendAbrMask) {
    case 1u:
        return sdk::kBlendAdditive;
    case 2u:
        return sdk::kBlendSubtractive;
    case kAbrQuarterAdditive:
        return sdk::kBlendQuarterAdditive;
    default:
        return sdk::kBlendAlpha;
    }
}

[[nodiscard]] Vec3 RotateY(Vec3 v, u8 direction) noexcept {
    const f32 rad = kFacingAnglesRad[direction & kFacingMask];
    const f32 c = std::cos(rad);
    const f32 s = std::sin(rad);
    return {v.x * c - v.z * s, v.y, v.x * s + v.z * c};
}

void AppendQuad(std::vector<sdk::MeshVertex>& verts, std::vector<u32>& indices,
                const std::array<Vec3, kQuadCornerCount>& p, const std::array<Vec2, kQuadCornerCount>& uv,
                sdk::Float3 normal, sdk::ColorRGBA color) {
    const u32 base = static_cast<u32>(verts.size());
    verts.push_back({{p[0].x, p[0].y, p[0].z}, {uv[0].x, uv[0].y}, color, normal});
    verts.push_back({{p[1].x, p[1].y, p[1].z}, {uv[1].x, uv[1].y}, color, normal});
    verts.push_back(
        {{p[kCornerBR].x, p[kCornerBR].y, p[kCornerBR].z}, {uv[kCornerBR].x, uv[kCornerBR].y}, color, normal});
    verts.push_back(
        {{p[kCornerBL].x, p[kCornerBL].y, p[kCornerBL].z}, {uv[kCornerBL].x, uv[kCornerBL].y}, color, normal});
    indices.push_back(base + 0u);
    indices.push_back(base + 1u);
    indices.push_back(base + 2u);
    indices.push_back(base + 0u);
    indices.push_back(base + 2u);
    indices.push_back(base + kQuadIndexLast);
}

[[nodiscard]] bool IsWaterCell(const FieldMap& area, usize idx) noexcept {
    return idx < area.cell_codes.size() && (area.cell_codes[idx] & kWaterCellCodeMask) == kWaterCellCodeValue;
}

[[nodiscard]] u8 RenderClassForLayer(u32 layer) noexcept {
    if (layer == kWaterTerrainLayer) return static_cast<u8>(ENGINE_RENDER_CLASS_WATER);
    if (layer == kOpaqueModelLayer) return static_cast<u8>(ENGINE_RENDER_CLASS_RAISED_PROP);
    return static_cast<u8>(ENGINE_RENDER_CLASS_TERRAIN);
}

void EmitTerrainQuad(const FieldMap& area, RenderScratch& scratch, u64 atlas_tex_id, u32 cols, u32 rows,
                     u32 total_slots, const std::array<Vec3, kQuadCornerCount>& verts, u32 raw_slot, bool default_semi,
                     u8 default_abr, bool is_water = false) {
    if (raw_slot >= total_slots) return;
    const u32 slot = scratch.slot_remap[raw_slot];
    if (slot >= total_slots) return;
    const f32 inv_cols = 1.0f / static_cast<f32>(cols);
    const f32 inv_rows = 1.0f / static_cast<f32>(rows);
    const f32 inset_u = area.atlas_width > 0u ? (0.25f / static_cast<f32>(area.atlas_width)) : 0.0f;
    const f32 inset_v = area.atlas_height > 0u ? (0.25f / static_cast<f32>(area.atlas_height)) : 0.0f;
    const u32 sx = slot % cols;
    const u32 sy = slot / cols;
    const f32 u0 = static_cast<f32>(sx) * inv_cols + inset_u;
    const f32 v0 = static_cast<f32>(sy) * inv_rows + inset_v;
    const f32 u1 = static_cast<f32>(sx + 1u) * inv_cols - inset_u;
    const f32 v1 = static_cast<f32>(sy + 1u) * inv_rows - inset_v;
    const std::array<Vec2, kQuadCornerCount> uvs{Vec2{u0, v0}, Vec2{u1, v0}, Vec2{u0, v1}, Vec2{u1, v1}};

    bool semi = default_semi;
    u8 abr = default_abr;
    if (slot < area.tile_blend.size()) {
        const u8 tb = area.tile_blend[slot];
        semi = (tb & kTileBlendSemiMask) != 0u;
        abr = static_cast<u8>((tb >> kTileBlendAbrShift) & kTileBlendAbrMask);
    }
    const u32 target_layer = is_water ? kWaterTerrainLayer : (semi ? kSemiLayer : kOpaqueTerrainLayer);
    auto& batch = scratch.AcquireBatch(atlas_tex_id, target_layer, BlendFromAbr(semi, abr), !semi);
    AppendQuad(batch.vertices, batch.indices, verts, uvs, {0.0f, 1.0f, 0.0f}, kWhiteColor);
    ++scratch.last_geometry_count;
}

void EmitTerrainCell(const FieldMap& area, RenderScratch& scratch, u64 atlas_id, u32 cols, u32 rows, u32 total_slots,
                     const std::vector<u16>& grid, const std::vector<std::array<f32, kQuadCornerCount>>& heights,
                     usize idx) {
    const u32 raw_slot = grid[idx];
    if (raw_slot == 0u) return;
    const usize col = idx % area.width;
    const usize row = idx / area.width;
    const f32 fx = static_cast<f32>(col);
    const f32 fz = static_cast<f32>(row);
    const auto& h = heights[idx];
    const std::array<Vec3, kQuadCornerCount> verts{Vec3{fx, h[0], fz}, Vec3{fx + 1.0f, h[1], fz},
                                                   Vec3{fx, h[2], fz + 1.0f}, Vec3{fx + 1.0f, h[3], fz + 1.0f}};
    EmitTerrainQuad(area, scratch, atlas_id, cols, rows, total_slots, verts, raw_slot, false, 0u,
                    IsWaterCell(area, idx));
}

void ApplyTileAnimations(const FieldMap& area, const FieldStory& story, u32 anim_tick,
                         std::vector<u32>& slot_remap) noexcept {
    const usize total_slots = slot_remap.size();
    for (const auto& anim : area.animations) {
        if (anim.slot >= total_slots || anim.period == 0u || anim.frames.empty()) continue;
        if (anim.gate_kind == TileAnimGate::Disabled) continue;
        if (anim.gate_kind == TileAnimGate::LocalFlag) {
            if (story.Test(anim.gate_flag, area.initial_chapter, 0u) == anim.gate_negated) continue;
        }
        const u32 phase = anim_tick % anim.period;
        for (const auto& [end_step, target_slot] : anim.frames) {
            if (phase <= end_step && target_slot < total_slots) {
                slot_remap[anim.slot] = target_slot;
                break;
            }
        }
    }
}

void ApplyActiveCellPatches(const FieldMap& area, const FieldStory& story, std::vector<u16>& grid,
                            std::vector<std::array<f32, kQuadCornerCount>>& heights) {
    grid.assign(area.grid.begin(), area.grid.end());
    heights.assign(area.corner_heights.begin(), area.corner_heights.end());
    for (const auto& patch : area.cell_patches) {
        if (patch.x >= area.width || patch.y >= area.height) continue;
        const usize idx = usize{patch.y} * area.width + patch.x;
        if (story.Test(patch.gate, area.initial_chapter, 0u)) {
            if (idx < grid.size()) grid[idx] = patch.grid;
            if (patch.has_corners && idx < heights.size()) heights[idx] = patch.corners;
        } else if (patch.has_false_branch) {
            if (idx < grid.size()) grid[idx] = patch.false_grid;
            if (patch.false_has_corners && idx < heights.size()) heights[idx] = patch.false_corners;
        }
    }
}

void BuildFieldTerrain(const FieldMap& area, const FieldStory& story, u32 anim_tick, RenderScratch& scratch) {
    const u32 cols = area.atlas_width / kTilePixels;
    const u32 rows = area.atlas_height / kTilePixels;
    const u32 total_slots = cols * rows;
    const usize cell_count = usize{area.width} * usize{area.height};
    if (total_slots == 0u || cell_count == 0u || area.grid.size() < cell_count ||
        area.corner_heights.size() < cell_count) {
        return;
    }
    scratch.slot_remap.resize(total_slots);
    std::ranges::iota(scratch.slot_remap, 0u);
    ApplyTileAnimations(area, story, anim_tick, scratch.slot_remap);

    const std::vector<u16>* active_grid = &area.grid;
    const std::vector<std::array<f32, kQuadCornerCount>>* active_heights = &area.corner_heights;
    if (!area.cell_patches.empty()) {
        ApplyActiveCellPatches(area, story, scratch.patched_grid, scratch.patched_heights);
        active_grid = &scratch.patched_grid;
        active_heights = &scratch.patched_heights;
    }
    for (usize idx = 0u; idx < cell_count; ++idx) {
        EmitTerrainCell(area, scratch, kAtlasTexBaseId, cols, rows, total_slots, *active_grid, *active_heights, idx);
    }
    for (const auto& q : area.geometry) {
        EmitTerrainQuad(area, scratch, kAtlasTexBaseId, cols, rows, total_slots, q.vertices, q.texture,
                        q.semi_transparent, q.abr);
    }
}

void EmitPlacementModel(const FieldMap& area, const Placement& p, RenderScratch& scratch) {
    const auto& model = area.models[*p.model_index];
    const f32 y = SampleVisualTerrainHeight(area, scratch, p.position);
    const Vec3 origin{p.position.x, y, p.position.y};
    for (const auto& q : model.quads) {
        if (q.texture >= area.model_textures.size()) continue;
        const auto& tex = area.model_textures[q.texture];
        std::array<Vec3, kQuadCornerCount> world_v{};
        std::array<Vec2, kQuadCornerCount> norm_uv = q.uv;
        bool pixel_uv = false;
        for (usize k = 0u; k < kQuadCornerCount; ++k) {
            world_v[k] = origin + RotateY(q.vertices[k], p.direction);
            if (std::abs(norm_uv[k].x) > 1.0f || std::abs(norm_uv[k].y) > 1.0f) pixel_uv = true;
        }
        if (pixel_uv && tex.width > 0u && tex.height > 0u) {
            const f32 inv_w = 1.0f / static_cast<f32>(tex.width);
            const f32 inv_h = 1.0f / static_cast<f32>(tex.height);
            for (usize k = 0u; k < kQuadCornerCount; ++k) norm_uv[k] = Vec2{norm_uv[k].x * inv_w, norm_uv[k].y * inv_h};
        }
        const Vec3 rn = RotateY(q.normal, p.direction);
        f32 shade = 1.0f;
        if (model.lit) {
            const f32 ndotl =
                std::max(0.0f, rn.x * kModelLightDir.x + rn.y * kModelLightDir.y + rn.z * kModelLightDir.z);
            shade = kModelAmbient + kModelDiffuse * ndotl;
        }
        auto& batch =
            scratch.AcquireBatch(kModelTexBaseId + q.texture, model.semi_transparent ? kSemiLayer : kOpaqueModelLayer,
                                 BlendFromAbr(model.semi_transparent, model.abr), !model.semi_transparent);
        AppendQuad(batch.vertices, batch.indices, world_v, norm_uv, {rn.x, rn.y, rn.z}, {shade, shade, shade, 1.0f});
        ++scratch.last_model_count;
        ++scratch.last_geometry_count;
    }
}

void BuildFieldModels(const FieldMap& area, const FieldStory& story, RenderScratch& scratch) {
    if (area.models.empty() || area.model_textures.empty()) return;
    for (const auto& p : area.placements) {
        if (!p.model_index.has_value() || !p.Active(story, area) || *p.model_index >= area.models.size()) continue;
        EmitPlacementModel(area, p, scratch);
    }
}

[[nodiscard]] u64 ComputeAnimGateSignature(const FieldMap& area, const FieldStory& story) noexcept {
    u64 hash = kFnvOffsetBasis;
    for (const auto& anim : area.animations) {
        if (anim.gate_kind != TileAnimGate::LocalFlag) continue;
        hash ^= story.Test(anim.gate_flag, area.initial_chapter, 0u) ? 1ULL : 0ULL;
        hash *= kFnvPrime;
    }
    return hash;
}

[[nodiscard]] u64 ComputePatchSignature(const FieldMap& area, const FieldStory& story) noexcept {
    u64 hash = kFnvOffsetBasis;
    for (const auto& patch : area.cell_patches) {
        hash ^= story.Test(patch.gate, area.initial_chapter, 0u) ? 1ULL : 0ULL;
        hash *= kFnvPrime;
    }
    return hash;
}

[[nodiscard]] u64 ComputeModelSignature(const FieldMap& area, const FieldStory& story) noexcept {
    u64 hash = kFnvOffsetBasis;
    for (const auto& p : area.placements) {
        if (!p.model_index.has_value()) continue;
        hash ^= u64{p.id} ^ (p.Active(story, area) ? (1ULL << kModelActiveBitShift) : 0ULL);
        hash *= kFnvPrime;
    }
    return hash;
}

bool UploadStaticBatches(const sdk::HostServiceTable* services, RenderScratch& scratch) {
    auto& cache = scratch.retained;
    for (usize i = 0u; i < scratch.active_batch_count; ++i) {
        const auto& batch = scratch.batches[i];
        if (batch.vertices.empty() || batch.indices.empty()) continue;
        const sdk::MeshDraw mesh{batch.vertices.data(),
                                 batch.vertices.size(),
                                 batch.indices.data(),
                                 batch.indices.size(),
                                 batch.texture_id,
                                 0u,
                                 batch.layer,
                                 batch.blend,
                                 true,
                                 batch.depth_write,
                                 false,
                                 false};
        const u64 handle = services->render->create_mesh(services->host, &mesh);
        if (handle == 0u) {
            scratch.ReleaseRetainedMeshes(services);
            return false;
        }
        cache.mesh_handles.push_back(handle);
        sdk::RetainedMeshDraw draw{};
        draw.mesh_handle = handle;
        std::ranges::copy(kIdentityTransform, draw.transform);
        draw.layer = batch.layer;
        draw.flash = false;
        cache.draws.push_back(draw);
    }
    return true;
}

bool BuildRetainedFieldCache(const sdk::HostServiceTable* services, const FieldMap& area, u32 area_index,
                             const FieldStory& story, u64 patch_sig, u64 model_sig, RenderScratch& scratch) {
    scratch.ReleaseRetainedMeshes(services);
    scratch.ResetBatches();
    scratch.last_geometry_count = 0u;
    scratch.last_model_count = 0u;

    auto& cache = scratch.retained;
    cache.services_host = services->host;
    cache.area_ptr = &area;
    cache.area_index = area_index;
    cache.patch_sig = patch_sig;
    cache.model_sig = model_sig;

    const u32 cols = area.atlas_width / kTilePixels;
    const u32 rows = area.atlas_height / kTilePixels;
    const u32 total_slots = cols * rows;
    const usize cell_count = usize{area.width} * usize{area.height};
    if (total_slots > 0u && cell_count > 0u && area.grid.size() >= cell_count &&
        area.corner_heights.size() >= cell_count) {
        scratch.slot_remap.resize(total_slots);
        std::ranges::iota(scratch.slot_remap, 0u);
        cache.is_animated_slot.assign(total_slots, 0u);
        for (const auto& anim : area.animations) {
            if (anim.slot < total_slots && anim.period > 0u && !anim.frames.empty() &&
                anim.gate_kind != TileAnimGate::Disabled) {
                cache.is_animated_slot[anim.slot] = 1u;
            }
        }
        const std::vector<u16>* active_grid = &area.grid;
        const std::vector<std::array<f32, kQuadCornerCount>>* active_heights = &area.corner_heights;
        if (!area.cell_patches.empty()) {
            ApplyActiveCellPatches(area, story, cache.patched_grid, cache.patched_heights);
            active_grid = &cache.patched_grid;
            active_heights = &cache.patched_heights;
        }
        for (usize idx = 0u; idx < cell_count; ++idx) {
            const u32 raw_slot = (*active_grid)[idx];
            if (raw_slot == 0u) continue;
            if (raw_slot < cache.is_animated_slot.size() && cache.is_animated_slot[raw_slot] != 0u) {
                cache.animated_cell_indices.push_back(static_cast<u32>(idx));
                continue;
            }
            EmitTerrainCell(area, scratch, kAtlasTexBaseId, cols, rows, total_slots, *active_grid, *active_heights,
                            idx);
        }
        for (usize gi = 0u; gi < area.geometry.size(); ++gi) {
            const auto& q = area.geometry[gi];
            if (q.texture < cache.is_animated_slot.size() && cache.is_animated_slot[q.texture] != 0u) {
                cache.animated_geom_indices.push_back(static_cast<u32>(gi));
                continue;
            }
            EmitTerrainQuad(area, scratch, kAtlasTexBaseId, cols, rows, total_slots, q.vertices, q.texture,
                            q.semi_transparent, q.abr);
        }
    }

    BuildFieldModels(area, story, scratch);
    cache.static_geometry_count = scratch.last_geometry_count;
    cache.static_model_count = scratch.last_model_count;
    if (!UploadStaticBatches(services, scratch)) return false;
    cache.valid = true;
    scratch.ResetBatches();
    return true;
}

void BuildAnimatedFieldTerrain(const FieldMap& area, const FieldStory& story, u32 anim_tick, u64 patch_sig,
                               RenderScratch& scratch) {
    const auto& retained = scratch.retained;
    if (retained.animated_cell_indices.empty() && retained.animated_geom_indices.empty()) return;
    const u32 cols = area.atlas_width / kTilePixels;
    const u32 rows = area.atlas_height / kTilePixels;
    const u32 total_slots = cols * rows;
    if (total_slots == 0u) return;

    AnimatedTerrainCache& anim_cache = scratch.anim_cache;
    const u64 gate_sig = ComputeAnimGateSignature(area, story);
    const bool same_context = anim_cache.valid && anim_cache.area_ptr == &area &&
                              anim_cache.area_index == retained.area_index && anim_cache.patch_sig == patch_sig &&
                              anim_cache.anim_gate_sig == gate_sig;
    if (same_context && anim_cache.last_anim_tick == anim_tick) {
        scratch.last_geometry_count += anim_cache.geom_count;
        scratch.meshes.assign(anim_cache.draws.begin(), anim_cache.draws.end());
        return;
    }

    scratch.slot_remap.resize(total_slots);
    std::ranges::iota(scratch.slot_remap, 0u);
    ApplyTileAnimations(area, story, anim_tick, scratch.slot_remap);
    if (same_context && scratch.slot_remap == anim_cache.last_slot_remap) {
        anim_cache.last_anim_tick = anim_tick;
        scratch.last_geometry_count += anim_cache.geom_count;
        scratch.meshes.assign(anim_cache.draws.begin(), anim_cache.draws.end());
        return;
    }

    const usize geom_before = scratch.last_geometry_count;
    const auto& active_grid = retained.patched_grid.empty() ? area.grid : retained.patched_grid;
    const auto& active_heights = retained.patched_heights.empty() ? area.corner_heights : retained.patched_heights;
    for (const u32 idx : retained.animated_cell_indices) {
        EmitTerrainCell(area, scratch, kAtlasTexBaseId, cols, rows, total_slots, active_grid, active_heights, idx);
    }
    for (const u32 gi : retained.animated_geom_indices) {
        const auto& q = area.geometry[gi];
        EmitTerrainQuad(area, scratch, kAtlasTexBaseId, cols, rows, total_slots, q.vertices, q.texture,
                        q.semi_transparent, q.abr);
    }

    anim_cache.area_ptr = &area;
    anim_cache.area_index = retained.area_index;
    anim_cache.patch_sig = patch_sig;
    anim_cache.anim_gate_sig = gate_sig;
    anim_cache.last_anim_tick = anim_tick;
    anim_cache.last_slot_remap = scratch.slot_remap;
    anim_cache.geom_count = scratch.last_geometry_count - geom_before;
    anim_cache.batches.resize(scratch.active_batch_count);
    anim_cache.draws.clear();
    anim_cache.draws.reserve(scratch.active_batch_count);
    for (usize i = 0u; i < scratch.active_batch_count; ++i) {
        auto& dst = anim_cache.batches[i];
        const auto& src = scratch.batches[i];
        dst.texture_id = src.texture_id;
        dst.layer = src.layer;
        dst.blend = src.blend;
        dst.depth_write = src.depth_write;
        dst.vertices = src.vertices;
        dst.indices = src.indices;
        if (dst.vertices.empty() || dst.indices.empty()) continue;
        anim_cache.draws.push_back(sdk::MeshDraw{dst.vertices.data(), dst.vertices.size(), dst.indices.data(),
                                                 dst.indices.size(), dst.texture_id, 0u, dst.layer, dst.blend, true,
                                                 dst.depth_write, false, false});
    }
    anim_cache.valid = true;
    scratch.meshes.assign(anim_cache.draws.begin(), anim_cache.draws.end());
    scratch.ResetBatches();
}

bool TryDrawRetainedField(const sdk::HostServiceTable* services, const FieldMap& area, u32 area_index,
                          const FieldStory& story, u32 anim_tick, RenderScratch& scratch) {
    if (services->render->create_mesh == nullptr || services->render->destroy_mesh == nullptr ||
        services->render->draw_retained_meshes == nullptr) {
        return false;
    }
    const u64 patch_sig = ComputePatchSignature(area, story);
    const u64 model_sig = ComputeModelSignature(area, story);
    const auto& cache = scratch.retained;
    const bool stale = !cache.valid || cache.services_host != services->host || cache.area_ptr != &area ||
                       cache.area_index != area_index || cache.patch_sig != patch_sig || cache.model_sig != model_sig;
    if (stale && !BuildRetainedFieldCache(services, area, area_index, story, patch_sig, model_sig, scratch)) {
        return false;
    }
    scratch.last_geometry_count = scratch.retained.static_geometry_count;
    scratch.last_model_count = scratch.retained.static_model_count;
    BuildAnimatedFieldTerrain(area, story, anim_tick, patch_sig, scratch);
    (void)services->render->draw_retained_meshes(services->host, scratch.retained.draws.data(),
                                                 scratch.retained.draws.size());
    return true;
}

} // namespace

// Resolves visual ground support height matching the exact TL-BR diagonal triangles rendered by EmitTerrainCell
// (using active story-patched corner heights when present; gameplay collision continues using SampleTerrainHeight).
f32 SampleVisualTerrainHeight(const FieldMap& area, const RenderScratch& scratch, Vec2 pos) noexcept {
    if (area.width == 0u || area.height == 0u || !std::isfinite(pos.x) || !std::isfinite(pos.y)) return 0.0f;
    const auto& heights = (scratch.retained.area_ptr == &area && !scratch.retained.patched_heights.empty())
                              ? scratch.retained.patched_heights
                              : (!scratch.patched_heights.empty() ? scratch.patched_heights : area.corner_heights);
    const usize expected = usize{area.width} * usize{area.height};
    if (heights.size() < expected) return 0.0f;

    const f32 max_x = static_cast<f32>(area.width) - 1e-4f;
    const f32 max_z = static_cast<f32>(area.height) - 1e-4f;
    const f32 cx = std::clamp(pos.x, 0.0f, std::max(0.0f, max_x));
    const f32 cz = std::clamp(pos.y, 0.0f, std::max(0.0f, max_z));
    const u32 col = std::min<u32>(area.width - 1u, static_cast<u32>(std::floor(cx)));
    const u32 row = std::min<u32>(area.height - 1u, static_cast<u32>(std::floor(cz)));
    const f32 u = std::clamp(cx - static_cast<f32>(col), 0.0f, 1.0f);
    const f32 v = std::clamp(cz - static_cast<f32>(row), 0.0f, 1.0f);
    const auto& h = heights[usize{row} * area.width + col];
    // AppendQuad splits each quad along TL(0) - BR(3): upper-right (0,1,3) for u >= v, lower-left (0,3,2) for u < v.
    if (u >= v) {
        return h[0] + (h[1] - h[0]) * u + (h[3] - h[1]) * v;
    }
    return h[0] + (h[3] - h[2]) * u + (h[2] - h[0]) * v;
}

void SceneHost::RenderFieldAreaGeometry(const sdk::HostServiceTable* services, const FieldMap& area, u32 area_index,
                                        const field::FieldCamera& camera, const FieldScene* field_scene,
                                        bool hide_field_actors, f64 alpha) const {
    if (!sdk::SupportsRender(services)) return;
    auto& scratch = m_render_subhost->scratch;
    scratch.ResetBatches();
    scratch.meshes.clear();
    scratch.draw_meta.clear();
    if (scratch.draw_meta.capacity() < kInitialDrawMetaReserve) {
        scratch.draw_meta.reserve(kInitialDrawMetaReserve);
    }
    scratch.last_geometry_count = 0u;
    scratch.last_model_count = 0u;

    const u32 anim_tick = static_cast<u32>(m_game_clock.TotalTicks());
    const f32 interp_alpha =
        (m_fade.active || !std::isfinite(alpha)) ? 1.0f : static_cast<f32>(std::clamp(alpha, 0.0, 1.0));
    UploadAreaTextures(services, m_content, area, area_index, scratch);

    const bool used_retained = TryDrawRetainedField(services, area, area_index, m_story, anim_tick, scratch);
    if (!used_retained) {
        BuildFieldTerrain(area, m_story, anim_tick, scratch);
        BuildFieldModels(area, m_story, scratch);
    }
    BuildFieldSprites(services, m_content, m_roster, area, area_index, m_story, m_flags, field_scene, hide_field_actors,
                      anim_tick, interp_alpha, scratch);

    const bool has_retained_meshes = used_retained && !scratch.retained.mesh_handles.empty();
    const bool used_fallback_presenter = !has_retained_meshes && scratch.active_batch_count == 0u &&
                                         scratch.meshes.empty() && area.width > 0u && area.height > 0u;
    if (used_fallback_presenter) {
        const f32 aspect = static_cast<f32>(m_viewport_w) / static_cast<f32>(std::max(1u, m_viewport_h));
        const auto stats = m_render_subhost->area_presenter.Present(
            area, camera, scratch.emitter,
            {.frame_count = m_tick_count, .aspect_ratio = aspect, .allow_widescreen = true});
        scratch.last_geometry_count = stats.terrain_quads;
        const auto draws = m_render_subhost->area_presenter.LastMeshDraws();
        scratch.meshes.assign(draws.begin(), draws.end());
    } else {
        scratch.meshes.reserve(scratch.meshes.size() + scratch.active_batch_count);
        for (usize i = 0u; i < scratch.active_batch_count; ++i) {
            const auto& batch = scratch.batches[i];
            if (batch.vertices.empty() || batch.indices.empty()) continue;
            scratch.meshes.push_back(sdk::MeshDraw{batch.vertices.data(), batch.vertices.size(), batch.indices.data(),
                                                   batch.indices.size(), batch.texture_id, 0u, batch.layer, batch.blend,
                                                   true, batch.depth_write, false, false});
        }
    }
    const usize retained_meta_count = has_retained_meshes ? scratch.retained.draws.size() : 0u;
    scratch.draw_meta.reserve(scratch.draw_meta.size() + retained_meta_count + scratch.meshes.size());
    if (has_retained_meshes) {
        for (const auto& rdraw : scratch.retained.draws) {
            sdk::DrawMeta meta{};
            meta.struct_size = static_cast<u32>(sizeof(sdk::DrawMeta));
            meta.draw_id = kRetainedTerrainDrawIdTag | (rdraw.mesh_handle & kDrawIdPayloadMask);
            meta.render_class = RenderClassForLayer(rdraw.layer);
            meta.flags = static_cast<u8>(ENGINE_DRAW_META_FLAG_NONE);
            meta.support_y = 0.0f;
            scratch.draw_meta.push_back(meta);
        }
    }
    for (usize i = 0u; i < scratch.meshes.size(); ++i) {
        sdk::DrawMeta meta{};
        meta.struct_size = static_cast<u32>(sizeof(sdk::DrawMeta));
        const u64 raw_id = scratch.meshes[i].texture_id ^ (u64{area_index} << kModelActiveBitShift) ^ u64 { i + 1u };
        meta.draw_id = kDynamicTerrainDrawIdTag | (raw_id & kDrawIdPayloadMask);
        meta.render_class = used_fallback_presenter ? static_cast<u8>(ENGINE_RENDER_CLASS_TERRAIN)
                                                    : RenderClassForLayer(scratch.meshes[i].layer);
        meta.flags = static_cast<u8>(ENGINE_DRAW_META_FLAG_NONE);
        meta.support_y = 0.0f;
        scratch.draw_meta.push_back(meta);
    }
    if (services->render->draw_meshes != nullptr) {
        (void)services->render->draw_meshes(services->host, scratch.meshes.data(), scratch.meshes.size());
    }

    if (services->render->set_environment != nullptr) {
        const bool is_interior = ClassifyInteriorArea(area, area_index);
        const sdk::ColorRGBA ambient =
            is_interior ? sdk::ColorRGBA{0.74f, 0.75f, 0.78f, 1.0f} : sdk::ColorRGBA{0.68f, 0.70f, 0.74f, 1.0f};
        const sdk::ColorRGBA sun =
            is_interior ? sdk::ColorRGBA{0.96f, 0.95f, 0.92f, 0.68f} : sdk::ColorRGBA{0.98f, 0.96f, 0.93f, 0.80f};
        sdk::SceneEnvironment env{ClampSafeColor(area.clear_color),
                                  ambient,
                                  {kModelLightDir.x, kModelLightDir.y, kModelLightDir.z},
                                  sun,
                                  0u,
                                  0.0f,
                                  0.0f,
                                  sdk::kTonemapOriginal,
                                  is_interior,
                                  1u,
                                  false};
        env.presentation_phase = 1u;
        (void)services->render->set_environment(services->host, &env);
    }
    if (services->render->set_camera != nullptr) {
        auto cam = camera.ToCameraView(true, field_scene != nullptr ? &field_scene->controller.Swirl() : nullptr);
        if (field_scene != nullptr && !field_scene->prev_party_pos.empty() && !field_scene->curr_party_pos.empty()) {
            const Vec3& prev = field_scene->prev_party_pos.front();
            const Vec3& curr = field_scene->curr_party_pos.front();
            const f32 back = 1.0f - interp_alpha;
            cam.target.x += (prev.x - curr.x) * back;
            cam.target.y += (prev.y - curr.y) * back;
            cam.target.z += (prev.z - curr.z) * back;
        }
        (void)services->render->set_camera(services->host, &cam);
    }
}

} // namespace bof3::scene
