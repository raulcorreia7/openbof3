#include "area/area_presenter.hpp"

#include <bof3/schema/map_geometry.hpp>

#include "field/field_simulation.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <numeric>
#include <utility>

namespace bof3 {
namespace {

constexpr u32 kTilePixels = 16u;
constexpr u8 kTileBlendSemiMask = 1u;
constexpr u8 kTileBlendAbrShift = 1u;
constexpr u8 kTileBlendAbrMask = 3u;
constexpr u8 kFacingMask = 7u;
constexpr u16 kGateAlwaysOnA = 0x4001u;
constexpr u16 kGateAlwaysOff = 0x4000u;
constexpr u16 kGateLocalNegatedMin = 0x2000u;
constexpr u16 kGateLocalNegatedMax = 0x4000u;
constexpr u16 kGateClassMask = 0xFF00u;
constexpr u16 kGateSceneRecord = 0xFA00u;
constexpr u16 kGateCameraYaw = 0xFB00u;
constexpr u16 kGateLookOrShop = 0xFC00u;
constexpr u16 kGateCellType = 0xFD00u;
constexpr u16 kGateSceneMode = 0xFE00u;
constexpr u16 kGateSceneScript = 0xFF00u;
constexpr u16 kGateQuadrantMask = 0x03u;
constexpr u16 kGateInvertBit = 0x04u;
constexpr f32 kQuadrantDegrees = 90.0f;
constexpr f32 kFullCircleDegrees = 360.0f;
constexpr f64 kDefaultAnimRateHz = 30.0;
constexpr f64 kAnimStepEpsilon = 1e-6;
constexpr u32 kOpaqueTerrainLayer = 1u;
constexpr u32 kOpaqueModelLayer = 2u;
constexpr u32 kSemiLayer = 3u;
constexpr u64 kAtlasTexBaseId = 0x100000ULL;
constexpr u64 kModelTexBaseId = 0x200000ULL;
constexpr u64 kSpriteTexBaseId = 0x300000ULL;
constexpr u64 kPlacementTexBaseId = 0x500000ULL;
constexpr u64 kPlacementOpenTexOffset = 0x100000ULL;
constexpr Vec3 kModelLightDir{0.35f, 0.85f, 0.40f};
constexpr f32 kModelAmbient = 0.55f;
constexpr f32 kModelDiffuse = 0.45f;
constexpr f32 kFacingMirrorDotEpsilon = 0.05f;
constexpr f32 kFacingOctantRad = math::kPi * 0.25f;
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

[[nodiscard]] bool FiniteColor(Vec4 c) noexcept {
    return std::isfinite(c.x) && std::isfinite(c.y) && std::isfinite(c.z) && std::isfinite(c.w);
}

constexpr f32 kFallbackClearR = 0.06f;
constexpr f32 kFallbackClearG = 0.07f;
constexpr f32 kFallbackClearB = 0.12f;
constexpr u8 kAbrQuarterAdditive = 3u;
constexpr u32 kLocalBankShift = 8u;
constexpr u32 kLocalBankMask = 31u;
constexpr u32 kLowByteMask = 255u;
constexpr u32 kLocalFlagHighShift = 6u;
constexpr u32 kLocalFlagBitMask = 63u;
constexpr usize kRgbaBytesPerPixel = 4u;
constexpr usize kCornerBL = 2u;
constexpr usize kCornerBR = 3u;
constexpr u32 kAreaModelTexShift = 16u;
constexpr f32 kMinForwardLen = 0.0001f;

[[nodiscard]] openbof::ColorRGBA SafeColor(Vec4 c) noexcept {
    if (!FiniteColor(c)) return {kFallbackClearR, kFallbackClearG, kFallbackClearB, 1.0f};
    return {std::clamp(c.x, 0.0f, 1.0f), std::clamp(c.y, 0.0f, 1.0f), std::clamp(c.z, 0.0f, 1.0f),
            std::clamp(c.w, 0.0f, 1.0f)};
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

[[nodiscard]] bool EvaluateSpecialGate(u16 gate, const PresentOptions& options) noexcept {
    const u16 cls = gate & kGateClassMask;
    const u8 low = static_cast<u8>(gate & kLowByteMask);
    switch (cls) {
    case kGateSceneScript:
        return options.scene_script_active != ((gate & 1u) != 0u);
    case kGateSceneMode:
        return options.scene_mode == low;
    case kGateCellType:
        return options.cell_type != low;
    case kGateLookOrShop:
        return options.camera_look_or_shop != ((gate & 1u) != 0u);
    case kGateCameraYaw: {
        const f32 norm_yaw =
            std::fmod(std::fmod(options.camera_yaw_deg, kFullCircleDegrees) + kFullCircleDegrees, kFullCircleDegrees);
        const u32 quad = static_cast<u32>(norm_yaw / kQuadrantDegrees) & kGateQuadrantMask;
        const bool match = std::cmp_equal(quad, gate & kGateQuadrantMask);
        return (gate & kGateInvertBit) != 0u ? !match : match;
    }
    case kGateSceneRecord:
        return options.scene_record == static_cast<i8>(low);
    default:
        return true;
    }
}

[[nodiscard]] bool GateOpen(const FieldStory& story, u16 gate, u32 initial_chapter, u32 room,
                            const PresentOptions& options) {
    if (gate == kGateAlwaysOnA) return true;
    if (gate == kGateAlwaysOff) return false;
    const u16 cls = gate & kGateClassMask;
    if (cls >= kGateSceneRecord) return EvaluateSpecialGate(gate, options);
    if (gate >= kGateLocalNegatedMin && gate < kGateLocalNegatedMax) {
        const u32 bank = ((gate >> kLocalBankShift) & kLocalBankMask) + ((gate & kLowByteMask) >> kLocalFlagHighShift);
        return !story.Test(FieldStory::LocalFlag(bank, gate & kLocalFlagBitMask), initial_chapter, room);
    }
    return story.Test(gate, initial_chapter, room);
}

[[nodiscard]] bool AnimGateOpen(const TileAnimation& anim, const FieldStory& story, u32 initial_chapter, u32 room,
                                const PresentOptions& options) noexcept {
    switch (anim.gate_kind) {
    case TileAnimGate::Always:
        return true;
    case TileAnimGate::Disabled:
        return false;
    case TileAnimGate::LocalFlag:
        return story.Test(anim.gate_flag, anim.gate_bank, room) != anim.gate_negated;
    default:
        return GateOpen(story, anim.gate_flag, initial_chapter, room, options);
    }
}

[[nodiscard]] u32 ResolveAnimSlot(const TileAnimation& anim, f64 sim_seconds) noexcept {
    if (anim.period == 0u || anim.frames.empty()) return anim.slot;
    const f64 rate = anim.frame_rate_hz > 0.0f ? static_cast<f64>(anim.frame_rate_hz) : kDefaultAnimRateHz;
    const u64 step = static_cast<u64>(std::floor(std::max(0.0, sim_seconds) * rate + kAnimStepEpsilon)) % anim.period;
    for (const auto& [last_step, target_slot] : anim.frames) {
        if (step <= last_step) return target_slot;
    }
    return anim.frames.back().second;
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

void AppendQuad(std::vector<openbof::MeshVertex>& verts, std::vector<u32>& indices,
                const std::array<Vec3, kQuadCornerCount>& p, const std::array<Vec2, kQuadCornerCount>& uv,
                openbof::Float3 normal, openbof::ColorRGBA color) {
    const u32 base = static_cast<u32>(verts.size());
    // Perimeter order from TL, TR, BL, BR corner layout.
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
    indices.push_back(base + kCornerBR);
}

[[nodiscard]] u64 ModelTexId(u32 area_index, usize model_tex_index) noexcept {
    return kModelTexBaseId + (u64{area_index} << kAreaModelTexShift) + model_tex_index;
}

} // namespace

void AreaPresenter::ClearCache() noexcept {
    m_tex_cache.clear();
}

bool AreaPresenter::UploadRawCached(const openbof::HostServiceTable* services, u64 tex_id, u32 width, u32 height,
                                    ByteSpan bytes, u64 revision, PresentStats& stats) {
    if (!openbof::SupportsRender(services) || services->render->upload_texture == nullptr) return false;
    if (width == 0u || height == 0u || bytes.size() != usize{width} * usize{height} * kRgbaBytesPerPixel) return false;

    const TextureStamp stamp{reinterpret_cast<uptr>(bytes.data()), bytes.size(), width, height, revision};
    if (const auto it = m_tex_cache.find(tex_id); it != m_tex_cache.end()) {
        const auto& prev = it->second;
        if (prev.data_ptr == stamp.data_ptr && prev.byte_count == stamp.byte_count && prev.width == stamp.width &&
            prev.height == stamp.height && prev.revision == stamp.revision) {
            ++stats.cache_hits;
            return true;
        }
    }
    const openbof::TextureUpload tex{tex_id,       width, height, reinterpret_cast<const u8*>(bytes.data()),
                                     bytes.size(), true};
    if (!services->render->upload_texture(services->host, &tex)) return false;
    m_tex_cache[tex_id] = stamp;
    ++stats.textures_uploaded;
    return true;
}

bool AreaPresenter::UploadImageCached(const openbof::HostServiceTable* services, u64 tex_id,
                                      const sim::RenderImage& img, u64 revision, PresentStats& stats) {
    if (!ValidImage(img)) return false;
    return UploadRawCached(services, tex_id, img.width, img.height, ImageBytes(img), revision, stats);
}

void AreaPresenter::UploadTextures(const openbof::HostServiceTable* services, const GameContent* content,
                                   const FieldMap& area, u32 area_index, u64 revision, PresentStats& stats) {
    if (area.atlas_width > 0u && area.atlas_height > 0u) {
        (void)UploadRawCached(services, kAtlasTexBaseId + area_index, area.atlas_width, area.atlas_height,
                              ByteSpan{area.atlas.data(), area.atlas.size()}, revision, stats);
    }
    for (usize i = 0u; i < area.model_textures.size(); ++i) {
        (void)UploadImageCached(services, ModelTexId(area_index, i), area.model_textures[i], revision, stats);
    }
    if (content != nullptr) {
        for (usize i = 0u; i < content->sprites.size(); ++i) {
            (void)UploadImageCached(services, kSpriteTexBaseId + i, content->sprites[i], revision, stats);
        }
    }
    for (const auto& p : area.placements) {
        const u64 closed_id = kPlacementTexBaseId + (u64{area_index} << 16u) + p.id;
        (void)UploadImageCached(services, closed_id, p.image, revision, stats);
        if (ValidImage(p.opened)) {
            (void)UploadImageCached(services, closed_id + kPlacementOpenTexOffset, p.opened, revision, stats);
        }
    }
}

AreaPresenter::MeshBatch& AreaPresenter::AcquireBatch(u64 texture_id, u32 layer, u8 blend, bool depth_write) {
    for (auto& batch : m_batches) {
        if (batch.texture_id == texture_id && batch.layer == layer && batch.blend == blend &&
            batch.depth_write == depth_write) {
            return batch;
        }
    }
    m_batches.push_back(MeshBatch{texture_id, layer, blend, depth_write, {}, {}});
    return m_batches.back();
}

namespace {

[[nodiscard]] bool ApplySingleCellPatch(const CellPatch& patch, const FieldMap& area, const FieldStory& story, u32 room,
                                        const PresentOptions& options, std::vector<u16>& patched_grid,
                                        std::vector<std::array<f32, kQuadCornerCount>>& patched_heights) {
    if (patch.x >= area.width || patch.y >= area.height) return false;
    const bool active = GateOpen(story, patch.gate, area.initial_chapter, room, options);
    if (!active && !patch.has_false_branch) return false;
    const usize idx = usize{patch.y} * area.width + patch.x;
    const u16 grid = active ? patch.grid : patch.false_grid;
    const bool has_corners = active ? patch.has_corners : patch.false_has_corners;
    if (grid != 0u) patched_grid[idx] = grid;
    if (has_corners) {
        patched_heights[idx] = active ? patch.corners : patch.false_corners;
        return true;
    }
    return false;
}

} // namespace

void AreaPresenter::BuildTerrainAndWalls(const FieldMap& area, const FieldStory& story, u64 atlas_tex_id,
                                         const PresentOptions& options, PresentStats& stats) {
    const u32 cols = area.atlas_width / kTilePixels;
    const u32 rows = area.atlas_height / kTilePixels;
    const u32 total_slots = cols * rows;
    const usize cell_count = usize{area.width} * usize{area.height};
    if (total_slots == 0u || cell_count == 0u || area.grid.size() < cell_count ||
        area.corner_heights.size() < cell_count) {
        return;
    }

    const u32 room = story.room.value_or(0u);
    m_slot_remap.resize(total_slots);
    std::ranges::iota(m_slot_remap, 0u);
    for (const auto& anim : area.animations) {
        if (anim.slot >= total_slots || !AnimGateOpen(anim, story, area.initial_chapter, room, options)) continue;
        const u32 resolved = ResolveAnimSlot(anim, options.sim_seconds);
        if (resolved < total_slots) {
            m_slot_remap[anim.slot] = resolved;
            ++stats.active_animations;
        }
    }

    m_patched_grid.assign(area.grid.begin(), area.grid.begin() + static_cast<isize>(cell_count));
    m_patched_heights.assign(area.corner_heights.begin(), area.corner_heights.begin() + static_cast<isize>(cell_count));
    bool any_height_patched = false;
    for (const auto& patch : area.cell_patches) {
        any_height_patched |=
            ApplySingleCellPatch(patch, area, story, room, options, m_patched_grid, m_patched_heights);
    }
    EmitTerrainQuadsAndWalls(area, story, room, atlas_tex_id, cols, rows, total_slots, any_height_patched, options,
                             stats);
}

void AreaPresenter::EmitTerrainQuad(const FieldMap& area, u64 atlas_tex_id, u32 cols, u32 rows, u32 total_slots,
                                    const std::array<Vec3, kQuadCornerCount>& verts, u32 raw_slot, bool default_semi,
                                    u8 default_abr, PresentStats& stats) {
    if (raw_slot >= total_slots) return;
    const u32 slot = m_slot_remap[raw_slot];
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
    constexpr openbof::ColorRGBA kWhite{1.0f, 1.0f, 1.0f, 1.0f};
    constexpr openbof::Float3 kUp{0.0f, 1.0f, 0.0f};

    bool semi = default_semi;
    u8 abr = default_abr;
    if (slot < area.tile_blend.size()) {
        const u8 tb = area.tile_blend[slot];
        semi = (tb & kTileBlendSemiMask) != 0u;
        abr = static_cast<u8>((tb >> kTileBlendAbrShift) & kTileBlendAbrMask);
    }
    auto& batch = AcquireBatch(atlas_tex_id, semi ? kSemiLayer : kOpaqueTerrainLayer, BlendFromAbr(semi, abr), !semi);
    AppendQuad(batch.vertices, batch.indices, verts, uvs, kUp, kWhite);
    ++stats.terrain_quads;
}

void AreaPresenter::AdjustPatchedWallHeights(const FieldMap& area, std::array<Vec3, kQuadCornerCount>& verts) const {
    const f32 base_x = std::min(verts[0].x, verts[kCornerBR].x);
    const f32 base_z = std::min(verts[0].z, verts[kCornerBR].z);
    if (base_x < 0.0f || base_z < 0.0f) return;
    const u32 cx = static_cast<u32>(std::floor(base_x));
    const u32 cz = static_cast<u32>(std::floor(base_z));
    if (cx >= area.width || cz >= area.height) return;
    const usize idx = usize{cz} * area.width + cx;
    const f32 orig_avg = (area.corner_heights[idx][0] + area.corner_heights[idx][1] + area.corner_heights[idx][2] +
                          area.corner_heights[idx][3]) *
                         0.25f;
    const f32 next_avg = (m_patched_heights[idx][0] + m_patched_heights[idx][1] + m_patched_heights[idx][2] +
                          m_patched_heights[idx][3]) *
                         0.25f;
    const f32 dy = next_avg - orig_avg;
    if (std::abs(dy) <= kMinForwardLen) return;
    for (Vec3& v : verts) v.y += dy;
}

void AreaPresenter::EmitTerrainQuadsAndWalls(const FieldMap& area, const FieldStory& story, u32 room, u64 atlas_tex_id,
                                             u32 cols, u32 rows, u32 total_slots, bool any_height_patched,
                                             const PresentOptions& options, PresentStats& stats) {
    for (u32 z = 0u; z < area.height; ++z) {
        for (u32 x = 0u; x < area.width; ++x) {
            const usize idx = usize{z} * area.width + x;
            const u32 raw_slot = m_patched_grid[idx];
            if (raw_slot == 0u) continue;
            const auto& h = m_patched_heights[idx];
            const f32 fx = static_cast<f32>(x);
            const f32 fz = static_cast<f32>(z);
            const std::array<Vec3, kQuadCornerCount> verts{Vec3{fx, h[0], fz}, Vec3{fx + 1.0f, h[1], fz},
                                                           Vec3{fx, h[2], fz + 1.0f}, Vec3{fx + 1.0f, h[3], fz + 1.0f}};
            EmitTerrainQuad(area, atlas_tex_id, cols, rows, total_slots, verts, raw_slot, false, 0u, stats);
        }
    }
    for (const auto& q : area.geometry) {
        if (!GateOpen(story, q.gate, area.initial_chapter, room, options)) continue;
        auto verts = q.vertices;
        if (any_height_patched) AdjustPatchedWallHeights(area, verts);
        EmitTerrainQuad(area, atlas_tex_id, cols, rows, total_slots, verts, q.texture, q.semi_transparent, q.abr,
                        stats);
    }
}

void AreaPresenter::EmitModelQuad(const FieldMap& area, u32 area_index, const AreaModel& model, const AreaModelQuad& q,
                                  Vec3 origin, u8 direction, PresentStats& stats) {
    if (q.texture >= area.model_textures.size()) return;
    const auto& tex = area.model_textures[q.texture];
    std::array<Vec3, kQuadCornerCount> world_v{};
    std::array<Vec2, kQuadCornerCount> norm_uv = q.uv;
    for (usize k = 0u; k < kQuadCornerCount; ++k) {
        world_v[k] = origin + RotateY(q.vertices[k], direction);
        if (tex.width > 0u && tex.height > 0u && (std::abs(norm_uv[k].x) > 1.0f || std::abs(norm_uv[k].y) > 1.0f)) {
            norm_uv[k] = {norm_uv[k].x / static_cast<f32>(tex.width), norm_uv[k].y / static_cast<f32>(tex.height)};
        }
    }
    const Vec3 rn = RotateY(q.normal, direction);
    f32 shade = 1.0f;
    if (model.lit) {
        const f32 ndotl = std::max(0.0f, rn.x * kModelLightDir.x + rn.y * kModelLightDir.y + rn.z * kModelLightDir.z);
        shade = kModelAmbient + kModelDiffuse * ndotl;
    }
    const u8 blend = BlendFromAbr(model.semi_transparent, model.abr);
    const u32 layer = model.semi_transparent ? kSemiLayer : kOpaqueModelLayer;
    auto& batch = AcquireBatch(ModelTexId(area_index, q.texture), layer, blend, !model.semi_transparent);
    AppendQuad(batch.vertices, batch.indices, world_v, norm_uv, {rn.x, rn.y, rn.z}, {shade, shade, shade, 1.0f});
    ++stats.model_quads;
}

void AreaPresenter::BuildAreaModels(const FieldMap& area, const FieldStory& story, u32 area_index,
                                    PresentStats& stats) {
    if (area.models.empty() || area.model_textures.empty()) return;
    for (const auto& p : area.placements) {
        if (!p.model_index.has_value() || !p.Active(story, area) || *p.model_index >= area.models.size()) continue;
        const auto& model = area.models[*p.model_index];
        const f32 y = SampleTerrainHeight(area.width, area.height, area.corner_heights, p.position);
        const Vec3 origin{p.position.x, y, p.position.y};
        for (const auto& q : model.quads) {
            EmitModelQuad(area, area_index, model, q, origin, p.direction, stats);
        }
    }
}

namespace {

[[nodiscard]] bool ShouldSkipBillboard(const entt::registry& reg, entt::entity e, bool hide_field_actors) noexcept {
    if (!hide_field_actors) return false;
    return reg.any_of<LeaderTag, FollowerTag, NpcTag, ChestTag, PropTag>(e);
}

[[nodiscard]] Vec3 CameraForwardXZ(const OrbitCamera& camera) noexcept {
    const Vec3 eye = camera.EyePosition();
    const Vec3 target = camera.Target();
    Vec3 fwd{target.x - eye.x, target.y - eye.y, target.z - eye.z};
    const f32 fwd_len = std::sqrt(fwd.x * fwd.x + fwd.y * fwd.y + fwd.z * fwd.z);
    if (fwd_len > kMinForwardLen) {
        return {fwd.x / fwd_len, fwd.y / fwd_len, fwd.z / fwd_len};
    }
    return {0.0f, 0.0f, -1.0f};
}

[[nodiscard]] bool ResolveBillboardMirror(const entt::registry& reg, entt::entity e, Vec2 cam_right,
                                          bool fallback) noexcept {
    if (!reg.any_of<LeaderTag, FollowerTag, NpcTag>(e)) return fallback;
    const auto* facing = reg.try_get<Facing>(e);
    if (facing == nullptr) return fallback;
    const Vec2 oct_dir = OctantUnitVector(facing->direction);
    const f32 dot_right = oct_dir.x * cam_right.x + oct_dir.y * cam_right.y;
    return std::abs(dot_right) > kFacingMirrorDotEpsilon ? (dot_right > 0.0f) : fallback;
}

} // namespace

void AreaPresenter::BuildBillboards(const sim::SimWorld& world, const FieldMap& area, const OrbitCamera& camera,
                                    const PresentOptions& options, PresentStats& stats) {
    m_sorted_sprites.clear();
    m_sprites.clear();
    const Vec3 eye = camera.EyePosition();
    const Vec3 fwd = CameraForwardXZ(camera);
    const u32 cols = std::max(1u, options.sprite_sheet_columns);
    const f32 col_w = 1.0f / static_cast<f32>(cols);
    const Vec2 cam_right = camera.Basis().right;
    const auto& reg = world.Registry();
    const bool has_heights = area.width > 0u && area.height > 0u && !area.corner_heights.empty();

    for (const auto [e, tr, spr] : reg.view<const Transform3D, const BillboardSprite>().each()) {
        if (!spr.visible || ShouldSkipBillboard(reg, e, options.hide_field_actors)) continue;
        u64 tex_id = spr.texture_id;
        const auto* chest = reg.try_get<ChestState>(e);
        const auto* ref = reg.try_get<FieldPlacementRef>(e);
        if (chest != nullptr && chest->opened && ref != nullptr && ref->opened_texture_id != 0u) {
            tex_id = ref->opened_texture_id;
        }
        Vec2 uv_min = spr.uv_min;
        Vec2 uv_max = spr.uv_max;
        if (const auto* anim = (cols > 1u ? reg.try_get<SpriteAnimator>(e) : nullptr)) {
            const u32 frame = anim->frame_index % cols;
            uv_min.x = static_cast<f32>(frame) * col_w;
            uv_max.x = static_cast<f32>(frame + 1u) * col_w;
        }
        f32 world_y = tr.position.y;
        if (has_heights) {
            world_y = std::max(world_y, SampleTerrainHeight(area.width, area.height, area.corner_heights,
                                                            {tr.position.x, tr.position.z}));
        }
        const f32 depth = (tr.position.x - eye.x) * fwd.x + (world_y - eye.y) * fwd.y + (tr.position.z - eye.z) * fwd.z;
        const bool mirror = ResolveBillboardMirror(reg, e, cam_right, spr.mirror);
        m_sorted_sprites.push_back({depth, openbof::SpriteDraw{{tr.position.x, world_y, tr.position.z},
                                                               {spr.size.x, spr.size.y},
                                                               {spr.pivot.x, spr.pivot.y},
                                                               {uv_min.x, uv_min.y},
                                                               {uv_max.x, uv_max.y},
                                                               SafeColor(spr.tint),
                                                               tex_id,
                                                               0u,
                                                               spr.layer,
                                                               spr.blend,
                                                               true,
                                                               mirror,
                                                               spr.depth_test,
                                                               spr.depth_write,
                                                               spr.flash}});
    }
    std::ranges::stable_sort(m_sorted_sprites,
                             [](const SortedSprite& a, const SortedSprite& b) { return a.depth > b.depth; });
    m_sprites.reserve(m_sorted_sprites.size());
    for (const auto& entry : m_sorted_sprites) m_sprites.push_back(entry.sprite);
    stats.sprite_count = m_sprites.size();
}

void AreaPresenter::EmitEnvironment(const openbof::HostServiceTable* services, const FieldMap& area,
                                    const PresentOptions& options) {
    if (!openbof::SupportsRender(services) || services->render->set_environment == nullptr) return;
    const f32 weather_intensity = options.interior ? 0.0f : std::clamp(options.weather_intensity, 0.0f, 1.0f);
    const u8 weather_kind = options.interior ? 0u : options.weather_kind;
    constexpr openbof::ColorRGBA kInteriorAmbient{0.48f, 0.46f, 0.44f, 1.0f};
    constexpr openbof::ColorRGBA kExteriorAmbient{0.58f, 0.62f, 0.68f, 1.0f};
    constexpr openbof::ColorRGBA kInteriorSun{0.75f, 0.70f, 0.60f, 1.0f};
    constexpr openbof::ColorRGBA kExteriorSun{1.0f, 0.96f, 0.88f, 1.0f};
    const openbof::SceneEnvironment env{
        SafeColor(area.clear_color),
        options.interior ? kInteriorAmbient : kExteriorAmbient,
        {kModelLightDir.x, kModelLightDir.y, kModelLightDir.z},
        options.interior ? kInteriorSun : kExteriorSun,
        weather_kind,
        weather_intensity,
        options.time_of_day,
        options.hd_lighting ? openbof::kTonemapAgx : openbof::kTonemapOriginal,
        options.interior,
        static_cast<u8>(options.allow_widescreen ? 1u : 0u),
        options.hd_lighting,
    };
    (void)services->render->set_environment(services->host, &env);
}

PresentStats AreaPresenter::Present(const openbof::HostServiceTable* services, const sim::SimWorld& world,
                                    const GameContent* content, const FieldMap& area, u32 area_index,
                                    const OrbitCamera& camera, const FieldStory& story, const PresentOptions& options) {
    PresentStats stats{};
    m_batches.clear();
    m_meshes.clear();

    if (!openbof::SupportsRender(services)) return stats;
    UploadTextures(services, content, area, area_index, options.content_revision, stats);
    BuildTerrainAndWalls(area, story, kAtlasTexBaseId + area_index, options, stats);
    BuildAreaModels(area, story, area_index, stats);
    BuildBillboards(world, area, camera, options, stats);

    EmitEnvironment(services, area, options);
    if (services->render->set_camera != nullptr) {
        const openbof::CameraView cam = camera.ToCameraView(options.allow_widescreen);
        (void)services->render->set_camera(services->host, &cam);
    }

    m_meshes.reserve(m_batches.size());
    for (const auto& batch : m_batches) {
        if (batch.vertices.empty() || batch.indices.empty()) continue;
        m_meshes.push_back(openbof::MeshDraw{
            batch.vertices.data(),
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
            false,
        });
    }
    stats.mesh_count = m_meshes.size();

    if (services->render->draw_meshes != nullptr) {
        (void)services->render->draw_meshes(services->host, m_meshes.data(), m_meshes.size());
    }
    if (services->render->draw_sprites != nullptr) {
        (void)services->render->draw_sprites(services->host, m_sprites.data(), m_sprites.size());
    }
    return stats;
}

} // namespace bof3
