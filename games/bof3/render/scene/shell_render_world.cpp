#include <bof3/assets/schema/map_geometry.hpp>

#include "scene_host_internal.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <numeric>
#include <string_view>

namespace bof3::scene {
namespace {

constexpr u64 kStampHashMix = 0x9e3779b97f4a7c15ULL;
constexpr u64 kFnvOffsetBasis = 14695981039346656037ULL;
constexpr u64 kFnvPrime = 1099511628211ULL;
constexpr u32 kStampWidthShift = 32u;
constexpr u32 kStampShiftLeft = 6u;
constexpr u32 kModelActiveBitShift = 32u;
constexpr usize kRgbaBytesPerPixel = 4u;
constexpr u32 kTilePixels = 16u;
constexpr u8 kTileBlendSemiMask = 1u;
constexpr u8 kTileBlendAbrShift = 1u;
constexpr u8 kTileBlendAbrMask = 3u;
constexpr u8 kFacingMask = 7u;
constexpr u32 kOpaqueTerrainLayer = 1u;
constexpr u32 kOpaqueModelLayer = 2u;
constexpr u32 kSemiLayer = 3u;
constexpr u32 kSpriteLayer = 4u;
constexpr u64 kModelTexBaseId = 0x200000ULL;
constexpr u64 kPlacementTexBaseId = 0x500000ULL;
constexpr u32 kAreaModelTexShift = 16u;
constexpr usize kCornerBL = 2u;
constexpr usize kCornerBR = 3u;
constexpr f32 kFacingOctantRad = math::kPi * 0.25f;
constexpr Vec3 kModelLightDir{0.35f, 0.85f, 0.40f};
constexpr f32 kModelAmbient = 0.55f;
constexpr f32 kModelDiffuse = 0.45f;
constexpr openbof::ColorRGBA kWhiteColor{1.0f, 1.0f, 1.0f, 1.0f};
constexpr u8 kAbrQuarterAdditive = 3u;
constexpr u32 kQuadIndexLast = 3u;
constexpr f32 kPartySpriteHeight = 1.5f;
constexpr f32 kPlacementSpriteHeight = 1.4f;
constexpr f32 kPsxPixelsPerTile = 28.444444f;
constexpr f32 kMinSpriteWorldSize = 0.45f;
constexpr f32 kMaxSpriteWorldSize = 4.5f;
constexpr usize kWhelpFieldBaseSlot = 43u;
constexpr usize kInitialScratchQuads = 256u;
constexpr usize kInitialScratchLabels = 128u;
constexpr usize kInitialScratchBatches = 32u;
constexpr usize kInitialScratchSlots = 1024u;
constexpr usize kInitialEmitterVerts = 1024u;
constexpr usize kInitialEmitterIndices = 1536u;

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

[[nodiscard]] openbof::ColorRGBA SafeColor(Vec4 c) noexcept {
    const auto clamp01 = [](f32 v) noexcept { return std::isfinite(v) ? std::clamp(v, 0.0f, 1.0f) : 0.0f; };
    return {clamp01(c.x), clamp01(c.y), clamp01(c.z), std::isfinite(c.w) ? std::clamp(c.w, 0.0f, 1.0f) : 1.0f};
}

[[nodiscard]] u8 BlendFromAbr(bool semi, u8 abr) noexcept {
    if (!semi) return openbof::kBlendAlpha;
    switch (abr & kTileBlendAbrMask) {
    case 1u:
        return openbof::kBlendAdditive;
    case 2u:
        return openbof::kBlendSubtractive;
    case kAbrQuarterAdditive:
        return openbof::kBlendQuarterAdditive;
    default:
        return openbof::kBlendAlpha;
    }
}

[[nodiscard]] Vec3 RotateY(Vec3 v, u8 direction) noexcept {
    const f32 rad = kFacingAnglesRad[direction & kFacingMask];
    const f32 c = std::cos(rad);
    const f32 s = std::sin(rad);
    return {v.x * c - v.z * s, v.y, v.x * s + v.z * c};
}

[[nodiscard]] ByteSpan ImageBytes(const sim::RenderImage& img) noexcept {
    return img.view.empty() ? ByteSpan{img.rgba.data(), img.rgba.size()} : img.view;
}

[[nodiscard]] bool ValidImage(const sim::RenderImage& img) noexcept {
    const ByteSpan span = ImageBytes(img);
    return img.width > 0u && img.height > 0u &&
           span.size() == usize{img.width} * usize{img.height} * kRgbaBytesPerPixel;
}

[[nodiscard]] openbof::Float2 ComputePsxSpriteWorldSize(const sim::RenderImage* img, f32 fallback_w,
                                                        f32 fallback_h) noexcept {
    if (img == nullptr || img->width == 0u || img->height == 0u) return {fallback_w, fallback_h};
    const f32 w =
        std::clamp(static_cast<f32>(img->width) / kPsxPixelsPerTile, kMinSpriteWorldSize, kMaxSpriteWorldSize);
    const f32 h =
        std::clamp(static_cast<f32>(img->height) / kPsxPixelsPerTile, kMinSpriteWorldSize, kMaxSpriteWorldSize);
    return {w, h};
}

[[nodiscard]] u64 StampBytes(u32 w, u32 h, ByteSpan bytes) noexcept {
    const u64 dim = ankerl::unordered_dense::hash<u64>{}((u64{w} << kStampWidthShift) | u64{h});
    if (bytes.empty()) return dim;
    const std::string_view sv{reinterpret_cast<const char*>(bytes.data()), bytes.size()};
    const u64 data = ankerl::unordered_dense::hash<std::string_view>{}(sv);
    return dim ^ (data + kStampHashMix + (dim << kStampShiftLeft) + (dim >> 2u));
}

void UploadRawCached(const openbof::HostServiceTable* services, ankerl::unordered_dense::map<u64, u64>& cache,
                     u64 tex_id, u32 width, u32 height, ByteSpan bytes) {
    if (!openbof::SupportsRender(services) || services->render->upload_texture == nullptr) return;
    if (width == 0u || height == 0u || bytes.size() != usize{width} * usize{height} * kRgbaBytesPerPixel) return;
    const u64 stamp = StampBytes(width, height, bytes);
    if (const auto it = cache.find(tex_id); it != cache.end() && it->second == stamp) return;
    const openbof::TextureUpload tex{tex_id,       width, height, reinterpret_cast<const u8*>(bytes.data()),
                                     bytes.size(), true};
    if (services->render->upload_texture(services->host, &tex)) {
        cache[tex_id] = stamp;
    }
}

void UploadImageCached(const openbof::HostServiceTable* services, ankerl::unordered_dense::map<u64, u64>& cache,
                       u64 tex_id, const sim::RenderImage& img) {
    if (!ValidImage(img)) return;
    UploadRawCached(services, cache, tex_id, img.width, img.height, ImageBytes(img));
}

void AppendQuad(std::vector<openbof::MeshVertex>& verts, std::vector<u32>& indices,
                const std::array<Vec3, kQuadCornerCount>& p, const std::array<Vec2, kQuadCornerCount>& uv,
                openbof::Float3 normal, openbof::ColorRGBA color) {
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

ShellMeshBatch& AcquireBatch(ShellRenderScratch& scratch, u64 texture_id, u32 layer, u8 blend, bool depth_write) {
    if (scratch.last_batch_idx < scratch.active_batch_count) {
        auto& cached = scratch.batches[scratch.last_batch_idx];
        if (cached.texture_id == texture_id && cached.layer == layer && cached.blend == blend &&
            cached.depth_write == depth_write) {
            return cached;
        }
    }
    const ShellBatchKey key{texture_id, layer, blend, depth_write};
    if (const auto it = scratch.batch_lookup.find(key); it != scratch.batch_lookup.end()) {
        scratch.last_batch_idx = it->second;
        return scratch.batches[it->second];
    }
    usize idx = scratch.active_batch_count;
    if (scratch.active_batch_count < scratch.batches.size()) {
        auto& batch = scratch.batches[scratch.active_batch_count++];
        batch.texture_id = texture_id;
        batch.layer = layer;
        batch.blend = blend;
        batch.depth_write = depth_write;
        batch.vertices.clear();
        batch.indices.clear();
    } else {
        scratch.batches.push_back(ShellMeshBatch{texture_id, layer, blend, depth_write, {}, {}});
        idx = scratch.batches.size() - 1u;
        scratch.active_batch_count = scratch.batches.size();
    }
    scratch.batch_lookup.emplace(key, idx);
    scratch.last_batch_idx = idx;
    return scratch.batches[idx];
}

void EmitTerrainQuad(const FieldMap& area, ShellRenderScratch& scratch, u64 atlas_tex_id, u32 cols, u32 rows,
                     u32 total_slots, const std::array<Vec3, kQuadCornerCount>& verts, u32 raw_slot, bool default_semi,
                     u8 default_abr) {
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
    auto& batch =
        AcquireBatch(scratch, atlas_tex_id, semi ? kSemiLayer : kOpaqueTerrainLayer, BlendFromAbr(semi, abr), !semi);
    AppendQuad(batch.vertices, batch.indices, verts, uvs, {0.0f, 1.0f, 0.0f}, kWhiteColor);
    ++scratch.last_geometry_count;
}

void UploadAreaTextures(const openbof::HostServiceTable* services, const GameContent* content, const FieldMap& area,
                        u32 area_index, ankerl::unordered_dense::map<u64, u64>& cache) {
    if (area.atlas_width > 0u && area.atlas_height > 0u) {
        UploadRawCached(services, cache, kAtlasTexBaseId, area.atlas_width, area.atlas_height,
                        ByteSpan{area.atlas.data(), area.atlas.size()});
    }
    for (usize i = 0u; i < area.model_textures.size(); ++i) {
        UploadImageCached(services, cache, kModelTexBaseId + i, area.model_textures[i]);
    }
    if (content != nullptr) {
        for (usize i = 0u; i < content->sprites.size(); ++i) {
            UploadImageCached(services, cache, kSpriteTexBaseId + i, content->sprites[i]);
        }
    }
    for (const auto& p : area.placements) {
        const u64 tid = kPlacementTexBaseId + (u64{area_index} << kAreaModelTexShift) + p.id;
        UploadImageCached(services, cache, tid, p.image);
    }
}

void ApplyTileAnimations(const FieldMap& area, const FieldStory& story, u32 anim_tick,
                         std::vector<u32>& slot_remap) noexcept {
    const usize total_slots = slot_remap.size();
    for (const auto& anim : area.animations) {
        if (anim.slot >= total_slots || anim.period == 0u || anim.frames.empty()) continue;
        if (anim.gate_kind == TileAnimGate::Disabled) continue;
        if (anim.gate_kind == TileAnimGate::LocalFlag) {
            const bool matched = story.Test(anim.gate_flag, area.initial_chapter, 0u);
            if (matched == anim.gate_negated) continue;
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
        const bool active = story.Test(patch.gate, area.initial_chapter, 0u);
        if (active) {
            if (idx < grid.size()) grid[idx] = patch.grid;
            if (patch.has_corners && idx < heights.size()) heights[idx] = patch.corners;
        } else if (patch.has_false_branch) {
            if (idx < grid.size()) grid[idx] = patch.false_grid;
            if (patch.false_has_corners && idx < heights.size()) heights[idx] = patch.false_corners;
        }
    }
}

void BuildFieldTerrain(const FieldMap& area, const FieldStory& story, u32 anim_tick, ShellRenderScratch& scratch) {
    const u32 cols = area.atlas_width / kTilePixels;
    const u32 rows = area.atlas_height / kTilePixels;
    const u32 total_slots = cols * rows;
    const usize cell_count = usize{area.width} * usize{area.height};
    if (total_slots == 0u || cell_count == 0u || area.grid.size() < cell_count ||
        area.corner_heights.size() < cell_count) {
        return;
    }
    const u64 atlas_id = kAtlasTexBaseId;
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

    for (u32 z = 0u; z < area.height; ++z) {
        for (u32 x = 0u; x < area.width; ++x) {
            const usize idx = usize{z} * area.width + x;
            const u32 raw_slot = (*active_grid)[idx];
            if (raw_slot == 0u) continue;
            const auto& h = (*active_heights)[idx];
            const f32 fx = static_cast<f32>(x);
            const f32 fz = static_cast<f32>(z);
            const std::array<Vec3, kQuadCornerCount> verts{Vec3{fx, h[0], fz}, Vec3{fx + 1.0f, h[1], fz},
                                                           Vec3{fx, h[2], fz + 1.0f}, Vec3{fx + 1.0f, h[3], fz + 1.0f}};
            EmitTerrainQuad(area, scratch, atlas_id, cols, rows, total_slots, verts, raw_slot, false, 0u);
        }
    }
    for (const auto& q : area.geometry) {
        EmitTerrainQuad(area, scratch, atlas_id, cols, rows, total_slots, q.vertices, q.texture, q.semi_transparent,
                        q.abr);
    }
}

void EmitPlacementModel(const FieldMap& area, const Placement& p, ShellRenderScratch& scratch) {
    const auto& model = area.models[*p.model_index];
    const f32 y = SampleTerrainHeight(area.width, area.height, area.corner_heights, p.position);
    const Vec3 origin{p.position.x, y, p.position.y};
    for (const auto& q : model.quads) {
        if (q.texture >= area.model_textures.size()) continue;
        const auto& tex = area.model_textures[q.texture];
        std::array<Vec3, kQuadCornerCount> world_v{};
        std::array<Vec2, kQuadCornerCount> norm_uv = q.uv;
        bool pixel_uv = false;
        for (usize k = 0u; k < kQuadCornerCount; ++k) {
            world_v[k] = origin + RotateY(q.vertices[k], p.direction);
            if (std::abs(norm_uv[k].x) > 1.0f || std::abs(norm_uv[k].y) > 1.0f) {
                pixel_uv = true;
            }
        }
        if (pixel_uv && tex.width > 0u && tex.height > 0u) {
            const f32 inv_w = 1.0f / static_cast<f32>(tex.width);
            const f32 inv_h = 1.0f / static_cast<f32>(tex.height);
            for (usize k = 0u; k < kQuadCornerCount; ++k) {
                norm_uv[k] = Vec2{norm_uv[k].x * inv_w, norm_uv[k].y * inv_h};
            }
        }
        const Vec3 rn = RotateY(q.normal, p.direction);
        f32 shade = 1.0f;
        if (model.lit) {
            const f32 ndotl =
                std::max(0.0f, rn.x * kModelLightDir.x + rn.y * kModelLightDir.y + rn.z * kModelLightDir.z);
            shade = kModelAmbient + kModelDiffuse * ndotl;
        }
        const u64 tid = kModelTexBaseId + q.texture;
        auto& batch = AcquireBatch(scratch, tid, model.semi_transparent ? kSemiLayer : kOpaqueModelLayer,
                                   BlendFromAbr(model.semi_transparent, model.abr), !model.semi_transparent);
        AppendQuad(batch.vertices, batch.indices, world_v, norm_uv, {rn.x, rn.y, rn.z}, {shade, shade, shade, 1.0f});
        ++scratch.last_model_count;
        ++scratch.last_geometry_count;
    }
}

void BuildFieldModels(const FieldMap& area, const FieldStory& story, ShellRenderScratch& scratch) {
    if (area.models.empty() || area.model_textures.empty()) return;
    for (const auto& p : area.placements) {
        if (!p.model_index.has_value() || !p.Active(story, area) || *p.model_index >= area.models.size()) continue;
        EmitPlacementModel(area, p, scratch);
    }
}

[[nodiscard]] usize ResolveFieldSpriteIndex(const GameContent& content, usize base_slot, CharacterForm form,
                                            u32 move_mode, bool facing_away, u32 anim_tick) noexcept {
    constexpr u32 kWalkAnimRate = 6u;
    constexpr u32 kRunAnimRate = 3u;
    constexpr u32 kWalkPhaseMask = 3u;
    constexpr u32 kRunModeMin = 2u;
    constexpr usize kBackSpriteCount = kPartySpriteSlotCount * 3u;
    constexpr std::array<usize, 4> kWalkPhaseOffsets{0u, kFieldSpriteStride, 0u, 2u * kFieldSpriteStride};
    constexpr std::array<usize, 4> kBackWalkOffsets{0u, kPartySpriteSlotCount, 0u, 2u * kPartySpriteSlotCount};
    constexpr std::array<usize, 4> kCompactWalkOffsets{0u, 1u, 0u, 2u};
    const u32 rate = (move_mode >= kRunModeMin) ? kRunAnimRate : kWalkAnimRate;
    const auto phase = static_cast<usize>((anim_tick / rate) & kWalkPhaseMask);
    if (form == CharacterForm::Whelp && content.sprites.size() > kWhelpFieldBaseSlot + 2u) {
        return kWhelpFieldBaseSlot + (move_mode != 0u ? kCompactWalkOffsets[phase] : 0u);
    }
    if (facing_away && base_slot < kPartySpriteSlotCount &&
        content.sprites.size() >= kBackFieldSpriteBase + kBackSpriteCount) {
        const usize back_idx = kBackFieldSpriteBase + base_slot + (move_mode != 0u ? kBackWalkOffsets[phase] : 0u);
        if (ValidImage(content.sprites[back_idx])) return back_idx;
    }
    const usize safe_slot = base_slot < content.sprites.size() ? base_slot : (base_slot % content.sprites.size());
    if (move_mode != 0u && content.sprites.size() > (2u * kFieldSpriteStride + base_slot)) {
        return base_slot + kWalkPhaseOffsets[phase];
    }
    return safe_slot;
}

[[nodiscard]] const sim::RenderImage* ResolvePartyActiveSprite(const openbof::HostServiceTable* services,
                                                               const GameContent* content, usize slot, usize party_idx,
                                                               CharacterForm form, u32 move_mode, bool facing_away,
                                                               bool personal_anim, u32 anim_tick,
                                                               ShellRenderScratch& scratch, u64& out_tex_id) {
    constexpr u64 kPartyAnimTexBase = 0x700000ULL;
    out_tex_id = 0u;
    if (content == nullptr) return nullptr;
    if (personal_anim && (kBattleSpriteBase + slot) < content->party_animations.size()) {
        if (const sim::RenderImage* frame =
                content->party_animations[kBattleSpriteBase + slot].attack.Sample(anim_tick);
            frame != nullptr && ValidImage(*frame)) {
            out_tex_id = kPartyAnimTexBase + party_idx;
            UploadImageCached(services, scratch.uploaded_stamps, out_tex_id, *frame);
            return frame;
        }
    }
    if (!content->sprites.empty()) {
        const usize sprite_idx = ResolveFieldSpriteIndex(*content, slot, form, move_mode, facing_away, anim_tick);
        out_tex_id = kSpriteTexBaseId + sprite_idx;
        if (sprite_idx < content->sprites.size() && ValidImage(content->sprites[sprite_idx])) {
            return &content->sprites[sprite_idx];
        }
        return nullptr;
    }
    if (!content->party_animations.empty()) {
        const usize anim_idx = (kBattleSpriteBase + slot < content->party_animations.size())
                                   ? (kBattleSpriteBase + slot)
                                   : (slot % content->party_animations.size());
        if (const sim::RenderImage* frame = content->party_animations[anim_idx].idle.Sample(anim_tick);
            frame != nullptr && ValidImage(*frame)) {
            out_tex_id = kPartyAnimTexBase + party_idx;
            UploadImageCached(services, scratch.uploaded_stamps, out_tex_id, *frame);
            return frame;
        }
    }
    return nullptr;
}

void BuildPartySprites(const openbof::HostServiceTable* services, const GameContent* content,
                       const sim::EntityStore& reg, const party::PartyRoster& roster, const FieldMap& area,
                       const FieldScene& field_scene, u32 anim_tick, f32 alpha, ShellRenderScratch& scratch) {
    constexpr usize kRightOctantMin = 1u;
    constexpr usize kRightOctantMax = 3u;
    constexpr usize kAwayOctantLeft = 7u;
    const auto party = field_scene.controller.Party();
    const f32 clamped_alpha = std::clamp(alpha, 0.0f, 1.0f);
    const i32 cam_oct = static_cast<i32>(std::lround(field_scene.controller.Camera().YawRadians() / kFacingOctantRad));
    for (usize i = 0u; i < party.size(); ++i) {
        if (!party[i].active) continue;
        const auto rel_oct = static_cast<usize>((static_cast<i32>(party[i].facing & kFacingMask) - cam_oct) & 7);
        const bool facing_away = (rel_oct == 0u || rel_oct == 1u || rel_oct == kAwayOctantLeft);
        const usize slot = (i < roster.active_members.size()) ? ResolvePartySpriteSlot(reg, roster.active_members[i])
                                                              : ResolvePartySpriteSlotFromForm(party[i].form);
        const u32 move_mode =
            std::max<u32>(party[i].mode, i < field::kMaxFieldPartySlots ? u32{field_scene.party_move_mode[i]} : 0u);
        u64 tex_id = 0u;
        const sim::RenderImage* active_img = ResolvePartyActiveSprite(
            services, content, slot, i, party[i].form, move_mode, facing_away,
            i == 0u && field_scene.controller.IsPersonalActionActive(), anim_tick, scratch, tex_id);
        Vec3 pos = party[i].position;
        if (i < field::kMaxFieldPartySlots) {
            const Vec3& prev = field_scene.prev_party_pos[i];
            const Vec3& curr = field_scene.curr_party_pos[i];
            pos = Vec3{
                prev.x + (curr.x - prev.x) * clamped_alpha,
                prev.y + (curr.y - prev.y) * clamped_alpha,
                prev.z + (curr.z - prev.z) * clamped_alpha,
            };
        }
        const f32 y =
            area.corner_heights.empty()
                ? pos.y
                : std::max(pos.y, SampleTerrainHeight(area.width, area.height, area.corner_heights, {pos.x, pos.z}));
        const bool flip_x = (rel_oct >= kRightOctantMin && rel_oct <= kRightOctantMax);
        const openbof::Float2 world_size = ComputePsxSpriteWorldSize(active_img, 1.0f, kPartySpriteHeight);
        scratch.sprites.push_back(openbof::SpriteDraw{{pos.x, y, pos.z},
                                                      world_size,
                                                      {0.5f, 1.0f},
                                                      {0.0f, 0.0f},
                                                      {1.0f, 1.0f},
                                                      kWhiteColor,
                                                      tex_id,
                                                      0u,
                                                      kSpriteLayer,
                                                      openbof::kBlendAlpha,
                                                      true,
                                                      flip_x,
                                                      true,
                                                      false,
                                                      false});
    }
}

[[nodiscard]] const NpcRuntimeState* FindNpcStateForPlacement(const FieldScene& field_scene, const Placement& p,
                                                              usize placement_index) noexcept {
    if (placement_index < field_scene.placement_to_npc_state.size()) {
        const u32 npc_idx = field_scene.placement_to_npc_state[placement_index];
        if (npc_idx == NpcRuntimeState::kInvalidPlacementIndex) return nullptr;
        if (npc_idx < field_scene.npc_states.size() && field_scene.npc_states[npc_idx].placement_id == p.id) {
            return &field_scene.npc_states[npc_idx];
        }
    }
    for (const auto& st : field_scene.npc_states) {
        if (st.placement_id == p.id) return &st;
    }
    return nullptr;
}

void ResolvePlacementPose(const Placement& p, usize placement_index, const FieldScene* field_scene, f32 alpha,
                          Vec2& out_pos, bool& out_flip) noexcept {
    out_pos = p.position;
    out_flip = p.facing_left;
    if (field_scene == nullptr) return;
    const NpcRuntimeState* st = FindNpcStateForPlacement(*field_scene, p, placement_index);
    if (st == nullptr) return;
    const f32 clamped_alpha = std::clamp(alpha, 0.0f, 1.0f);
    out_pos = Vec2{
        st->prev_position.x + (st->position.x - st->prev_position.x) * clamped_alpha,
        st->prev_position.y + (st->position.y - st->prev_position.y) * clamped_alpha,
    };
    out_flip = st->facing_left;
}

void BuildPlacementSprites(const openbof::HostServiceTable* services, const FieldMap& area, u32 area_index,
                           const FieldStory& story, const bof3::core::FlagBank& flags, const FieldScene* field_scene,
                           u32 anim_tick, f32 alpha, ShellRenderScratch& scratch) {
    constexpr u32 kChestFlagBase = 512u;
    constexpr u32 kChestFlagsPerArea = 32u;
    constexpr u32 kChestSlotMask = 31u;
    constexpr u64 kDynamicPlacementTexBase = 0x600000ULL;
    for (usize idx = 0u; idx < area.placements.size(); ++idx) {
        const auto& p = area.placements[idx];
        if (p.model_index.has_value() || !p.Active(story, area)) continue;
        Vec2 ppos{};
        bool pflip = true;
        ResolvePlacementPose(p, idx, field_scene, alpha, ppos, pflip);

        const sim::RenderImage* active_img = &p.image;
        u64 tid = kPlacementTexBaseId + (u64{area_index} << kAreaModelTexShift) + p.id;
        if (p.kind == PlacementKind::Chest &&
            flags.Test(kChestFlagBase + (area_index * kChestFlagsPerArea + (p.id & kChestSlotMask))) &&
            ValidImage(p.opened)) {
            active_img = &p.opened;
            tid = kDynamicPlacementTexBase + (u64{area_index} << kAreaModelTexShift) + p.id;
            UploadImageCached(services, scratch.uploaded_stamps, tid, *active_img);
        } else if (p.motion.Duration() > 0u) {
            if (const sim::RenderImage* frame = p.motion.Sample(anim_tick); frame != nullptr && ValidImage(*frame)) {
                active_img = frame;
                tid = kDynamicPlacementTexBase + (u64{area_index} << kAreaModelTexShift) + p.id;
                UploadImageCached(services, scratch.uploaded_stamps, tid, *active_img);
            }
        }
        if (!ValidImage(*active_img)) continue;
        const f32 y = SampleTerrainHeight(area.width, area.height, area.corner_heights, ppos);
        const openbof::Float2 world_size = ComputePsxSpriteWorldSize(active_img, 1.0f, kPlacementSpriteHeight);
        scratch.sprites.push_back(openbof::SpriteDraw{{ppos.x, y, ppos.y},
                                                      world_size,
                                                      {0.5f, 1.0f},
                                                      {0.0f, 0.0f},
                                                      {1.0f, 1.0f},
                                                      kWhiteColor,
                                                      tid,
                                                      0u,
                                                      kSpriteLayer,
                                                      openbof::kBlendAlpha,
                                                      true,
                                                      pflip,
                                                      true,
                                                      false,
                                                      false});
    }
}

void BuildFieldSprites(const openbof::HostServiceTable* services, const GameContent* content,
                       const sim::EntityStore& reg, const party::PartyRoster& roster, const FieldMap& area,
                       u32 area_index, const FieldStory& story, const bof3::core::FlagBank& flags,
                       const FieldScene* field_scene, bool hide_field_actors, u32 anim_tick, f32 alpha,
                       ShellRenderScratch& scratch) {
    if (hide_field_actors) return;
    if (field_scene != nullptr) {
        BuildPartySprites(services, content, reg, roster, area, *field_scene, anim_tick, alpha, scratch);
    }
    BuildPlacementSprites(services, area, area_index, story, flags, field_scene, anim_tick, alpha, scratch);
}

} // namespace

usize ResolvePartySpriteSlot(const sim::EntityStore& reg, sim::Entity entity) noexcept {
    if (!reg.valid(entity)) return 0u;
    const auto* id = reg.try_get<CharacterIdentity>(entity);
    if (id == nullptr) return 0u;
    usize len = 0u;
    while (len < id->name.size() && id->name[len] != '\0') ++len;
    const StrView name{id->name.data(), len};
    constexpr std::array<std::pair<StrView, usize>, kPartySpriteSlotCount> kSlotNames{{
        {"Ryu", 0u},
        {"Nina", 1u},
        {"Rei", 2u},
        {"Teepo", 3u},
        {"Momo", 4u},
        {"Peco", 5u},
        {"Garr", 6u},
    }};
    for (const auto& [canonical, slot] : kSlotNames) {
        if (name == canonical) return slot;
    }
    return static_cast<usize>(id->character_id % kPartySpriteSlotCount);
}

usize ResolvePartySpriteSlotFromForm(CharacterForm form) noexcept {
    constexpr usize kSlotRyu = 0u;
    constexpr usize kSlotNina = 1u;
    constexpr usize kSlotRei = 2u;
    constexpr usize kSlotTeepo = 3u;
    constexpr usize kSlotMomo = 4u;
    constexpr usize kSlotPeco = 5u;
    constexpr usize kSlotGarr = 6u;
    switch (form) {
    case CharacterForm::NinaChild:
    case CharacterForm::NinaAdult:
        return kSlotNina;
    case CharacterForm::Rei:
        return kSlotRei;
    case CharacterForm::Teepo:
        return kSlotTeepo;
    case CharacterForm::Momo:
        return kSlotMomo;
    case CharacterForm::Peco:
        return kSlotPeco;
    case CharacterForm::Garr:
        return kSlotGarr;
    case CharacterForm::RyuChild:
    case CharacterForm::RyuAdult:
    case CharacterForm::Whelp:
    case CharacterForm::None:
        return kSlotRyu;
    }
    return kSlotRyu;
}

void ShellRenderScratch::PreReserve() {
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

void ShellRenderScratch::ResetBatches() noexcept {
    for (usize i = 0u; i < active_batch_count; ++i) {
        batches[i].vertices.clear();
        batches[i].indices.clear();
    }
    active_batch_count = 0u;
    last_batch_idx = 0u;
    batch_lookup.clear();
}

void ShellRenderScratch::ReleaseRetainedMeshes(const openbof::HostServiceTable* services) noexcept {
    if (services != nullptr && services->host == retained.services_host && openbof::SupportsRender(services) &&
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

namespace {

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

[[nodiscard]] bool CanUseRetainedMeshes(const openbof::HostServiceTable* services) noexcept {
    return services->render->create_mesh != nullptr && services->render->destroy_mesh != nullptr &&
           services->render->draw_retained_meshes != nullptr;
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

void BuildAnimatedSlotMask(const FieldMap& area, u32 total_slots, std::vector<u8>& mask) {
    mask.assign(total_slots, 0u);
    for (const auto& anim : area.animations) {
        if (anim.slot >= total_slots || anim.period == 0u || anim.frames.empty()) continue;
        if (anim.gate_kind == TileAnimGate::Disabled) continue;
        mask[anim.slot] = 1u;
    }
}

void EmitTerrainCell(const FieldMap& area, ShellRenderScratch& scratch, u64 atlas_id, u32 cols, u32 rows,
                     u32 total_slots, const std::vector<u16>& grid,
                     const std::vector<std::array<f32, kQuadCornerCount>>& heights, usize idx) {
    const u32 raw_slot = grid[idx];
    if (raw_slot == 0u) return;
    const u32 x = static_cast<u32>(idx % area.width);
    const u32 z = static_cast<u32>(idx / area.width);
    const auto& h = heights[idx];
    const f32 fx = static_cast<f32>(x);
    const f32 fz = static_cast<f32>(z);
    const std::array<Vec3, kQuadCornerCount> verts{Vec3{fx, h[0], fz}, Vec3{fx + 1.0f, h[1], fz},
                                                   Vec3{fx, h[2], fz + 1.0f}, Vec3{fx + 1.0f, h[3], fz + 1.0f}};
    EmitTerrainQuad(area, scratch, atlas_id, cols, rows, total_slots, verts, raw_slot, false, 0u);
}

bool UploadStaticBatches(const openbof::HostServiceTable* services, ShellRenderScratch& scratch) {
    auto& cache = scratch.retained;
    for (usize i = 0u; i < scratch.active_batch_count; ++i) {
        const auto& batch = scratch.batches[i];
        if (batch.vertices.empty() || batch.indices.empty()) continue;
        const openbof::MeshDraw mesh{batch.vertices.data(),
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
        openbof::RetainedMeshDraw draw{};
        draw.mesh_handle = handle;
        std::ranges::copy(kIdentityTransform, draw.transform);
        draw.layer = batch.layer;
        draw.flash = false;
        cache.draws.push_back(draw);
    }
    return true;
}

bool BuildRetainedFieldCache(const openbof::HostServiceTable* services, const FieldMap& area, u32 area_index,
                             const FieldStory& story, u64 patch_sig, u64 model_sig, ShellRenderScratch& scratch) {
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
        const u64 atlas_id = kAtlasTexBaseId;
        scratch.slot_remap.resize(total_slots);
        std::ranges::iota(scratch.slot_remap, 0u);
        BuildAnimatedSlotMask(area, total_slots, cache.is_animated_slot);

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
            EmitTerrainCell(area, scratch, atlas_id, cols, rows, total_slots, *active_grid, *active_heights, idx);
        }
        for (usize gi = 0u; gi < area.geometry.size(); ++gi) {
            const auto& q = area.geometry[gi];
            if (q.texture < cache.is_animated_slot.size() && cache.is_animated_slot[q.texture] != 0u) {
                cache.animated_geom_indices.push_back(static_cast<u32>(gi));
                continue;
            }
            EmitTerrainQuad(area, scratch, atlas_id, cols, rows, total_slots, q.vertices, q.texture, q.semi_transparent,
                            q.abr);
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

void BuildAnimatedFieldTerrain(const FieldMap& area, const FieldStory& story, u32 anim_tick,
                               ShellRenderScratch& scratch) {
    const auto& cache = scratch.retained;
    if (cache.animated_cell_indices.empty() && cache.animated_geom_indices.empty()) return;
    const u32 cols = area.atlas_width / kTilePixels;
    const u32 rows = area.atlas_height / kTilePixels;
    const u32 total_slots = cols * rows;
    if (total_slots == 0u) return;
    const u64 atlas_id = kAtlasTexBaseId;
    scratch.slot_remap.resize(total_slots);
    std::ranges::iota(scratch.slot_remap, 0u);
    ApplyTileAnimations(area, story, anim_tick, scratch.slot_remap);

    const auto& active_grid = cache.patched_grid.empty() ? area.grid : cache.patched_grid;
    const auto& active_heights = cache.patched_heights.empty() ? area.corner_heights : cache.patched_heights;
    for (const u32 idx : cache.animated_cell_indices) {
        EmitTerrainCell(area, scratch, atlas_id, cols, rows, total_slots, active_grid, active_heights, idx);
    }
    for (const u32 gi : cache.animated_geom_indices) {
        const auto& q = area.geometry[gi];
        EmitTerrainQuad(area, scratch, atlas_id, cols, rows, total_slots, q.vertices, q.texture, q.semi_transparent,
                        q.abr);
    }
}

bool TryDrawRetainedField(const openbof::HostServiceTable* services, const FieldMap& area, u32 area_index,
                          const FieldStory& story, u32 anim_tick, ShellRenderScratch& scratch) {
    if (!CanUseRetainedMeshes(services)) return false;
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
    BuildAnimatedFieldTerrain(area, story, anim_tick, scratch);
    (void)services->render->draw_retained_meshes(services->host, scratch.retained.draws.data(),
                                                 scratch.retained.draws.size());
    return true;
}

} // namespace

void ShellHost::RenderFieldAreaGeometry(const openbof::HostServiceTable* services, const FieldMap& area, u32 area_index,
                                        const field::FieldCamera& camera, const FieldScene* field_scene,
                                        bool hide_field_actors) const {
    if (!openbof::SupportsRender(services)) return;
    m_render.ResetBatches();
    m_render.meshes.clear();
    m_render.last_geometry_count = 0u;
    m_render.last_model_count = 0u;

    const u32 anim_tick = static_cast<u32>(m_game_clock.TotalTicks());
    const f32 interp_alpha = static_cast<f32>(m_game_clock.Alpha());
    UploadAreaTextures(services, m_content, area, area_index, m_render.uploaded_stamps);

    const bool used_retained = TryDrawRetainedField(services, area, area_index, m_story, anim_tick, m_render);
    if (!used_retained) {
        BuildFieldTerrain(area, m_story, anim_tick, m_render);
        BuildFieldModels(area, m_story, m_render);
    }
    BuildFieldSprites(services, m_content, m_world.Registry(), m_roster, area, area_index, m_story, m_flags,
                      field_scene, hide_field_actors, anim_tick, interp_alpha, m_render);

    const bool has_retained_meshes = used_retained && !m_render.retained.mesh_handles.empty();
    if (!has_retained_meshes && m_render.active_batch_count == 0u && area.width > 0u && area.height > 0u) {
        const f32 aspect = static_cast<f32>(m_viewport_w) / static_cast<f32>(std::max(1u, m_viewport_h));
        const auto stats =
            m_area_presenter.Present(area, camera, m_render.emitter,
                                     {.frame_count = m_tick_count, .aspect_ratio = aspect, .allow_widescreen = true});
        m_render.last_geometry_count = stats.terrain_quads;
        const auto draws = m_area_presenter.LastMeshDraws();
        m_render.meshes.assign(draws.begin(), draws.end());
        if (services->render->draw_meshes != nullptr) {
            (void)services->render->draw_meshes(services->host, m_render.meshes.data(), m_render.meshes.size());
        }
    } else {
        m_render.meshes.reserve(m_render.active_batch_count);
        for (usize i = 0u; i < m_render.active_batch_count; ++i) {
            const auto& batch = m_render.batches[i];
            if (batch.vertices.empty() || batch.indices.empty()) continue;
            m_render.meshes.push_back(openbof::MeshDraw{
                batch.vertices.data(), batch.vertices.size(), batch.indices.data(), batch.indices.size(),
                batch.texture_id, 0u, batch.layer, batch.blend, true, batch.depth_write, false, false});
        }
        if (services->render->draw_meshes != nullptr) {
            (void)services->render->draw_meshes(services->host, m_render.meshes.data(), m_render.meshes.size());
        }
    }

    if (services->render->set_environment != nullptr) {
        const openbof::SceneEnvironment env{SafeColor(area.clear_color),
                                            {0.58f, 0.62f, 0.68f, 1.0f},
                                            {kModelLightDir.x, kModelLightDir.y, kModelLightDir.z},
                                            {1.0f, 0.96f, 0.88f, 1.0f},
                                            0u,
                                            0.0f,
                                            0.0f,
                                            openbof::kTonemapOriginal,
                                            false,
                                            1u,
                                            false};
        (void)services->render->set_environment(services->host, &env);
    }
    if (services->render->set_camera != nullptr) {
        const auto cam = camera.ToCameraView(true, field_scene != nullptr ? &field_scene->controller.Swirl() : nullptr);
        (void)services->render->set_camera(services->host, &cam);
    }
    if (services->render->draw_sprites != nullptr) {
        (void)services->render->draw_sprites(services->host, m_render.sprites.data(), m_render.sprites.size());
    }
}

} // namespace bof3::scene
