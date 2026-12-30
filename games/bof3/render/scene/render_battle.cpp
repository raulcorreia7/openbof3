#include <bof3/render/ui/widgets_render.hpp>

#include "host_internal.hpp"
#include "render_scratch.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <format>
#include <limits>

namespace bof3::scene {
namespace {

constexpr usize kRgbaBytesPerPixel = 4u;
constexpr u32 kSpriteLayer = 4u;
constexpr u64 kEnemyTexBaseId = 0x400000ULL;
constexpr u64 kAnimFrameTexNamespace = 0xA000'0000'0000'0000ULL;
constexpr u32 kAnimTexKindShift = 56u;
constexpr u32 kAnimTexSpriteShift = 24u;
constexpr u32 kAnimTexClipShift = 20u;
constexpr u32 kAnimTexFrameShift = 8u;
constexpr u64 kAnimTexKindMask = 0xFu;
constexpr u64 kAnimTexSpriteMask = 0xFFFF'FFFFu;
constexpr u64 kAnimTexClipMask = 0xFu;
constexpr u64 kAnimTexFrameMask = 0xFFFu;
constexpr u64 kAnimTexGenMask = 0xFFu;
constexpr u32 kAnimKindBattleEnemy = 3u;
constexpr u32 kAnimKindBattleParty = 4u;
constexpr u8 kAnimClipStatic = 0u;
constexpr u8 kAnimClipIdle = 1u;
constexpr u8 kAnimClipAttack = 2u;
constexpr usize kBattleSubmenuPageSize = 8u;
constexpr sdk::ColorRGBA kBattleClearColor{0.04f, 0.05f, 0.10f, 1.0f};
constexpr sdk::ColorRGBA kWhiteColor{1.0f, 1.0f, 1.0f, 1.0f};
constexpr f32 kBattleCamCenter = 12.0f;
constexpr f32 kBattleEnemySpriteSize = 1.6f;
constexpr f32 kBattleLungeOffset = 0.9f;
constexpr usize kDragonSpriteBaseSlot = 34u;
constexpr usize kWhelpBattleSpriteSlot = 46u;
constexpr usize kAdultRyuBattleSlot = 51u;
constexpr usize kAdultNinaBattleSlot = 52u;
constexpr usize kKaiserDragonBattleSlot = 53u;
constexpr usize kAltDragonSpriteBaseSlot = 55u;
constexpr usize kDragonBaseFormCount = 9u;
constexpr f32 kBattleRingCenterX = 136.0f;
constexpr f32 kBattleRingCenterY = 104.0f;
constexpr usize kBattlePartyCardInlineCap = 8u;
constexpr u32 kPortraitActorMod = 7u;
constexpr sdk::ColorRGBA kHurtFlashColor{1.0f, 0.35f, 0.35f, 1.0f};
constexpr sdk::ColorRGBA kGuardTintColor{0.78f, 0.88f, 1.0f, 1.0f};
constexpr sdk::ColorRGBA kKoTintColor{0.55f, 0.55f, 0.62f, 0.65f};
constexpr f32 kBattleHurtRecoilZ = 0.35f;
constexpr f32 kVictoryHopHeight = 0.22f;
constexpr u32 kVictoryHopPeriod = 16u;
constexpr u32 kVictoryHopHalfPeriod = 8u;
constexpr u8 kEnemyDeathDissolveTicks = 18u;
constexpr f32 kBattleEnemySpacingX = 1.8f;
constexpr f32 kBattleEnemyOffsetZ = 1.6f;
constexpr f32 kMyriaEnemyOffsetZ = 0.85f;
constexpr f32 kBattlePartyOffsetZ = 1.4f;
constexpr f32 kMyriaPartyOffsetZ = 1.15f;
constexpr u32 kMyriaFightAreaId = 198u;
constexpr u32 kMyriaBossId = 55u;
constexpr u32 kMyriaEnemyId = 181u;
constexpr f32 kLogicalScreenW = 320.0f;
constexpr f32 kLogicalScreenH = 240.0f;
constexpr f32 kPopupHeadHeight = 1.15f;
constexpr f32 kPopupBounceHeightPx = 10.0f;
constexpr f32 kPopupBounceDuration = 14.0f;

[[nodiscard]] bool ValidImage(const sim::RenderImage& img) noexcept {
    const ByteSpan span = img.view.empty() ? ByteSpan{img.rgba.data(), img.rgba.size()} : img.view;
    return img.width > 0u && img.height > 0u &&
           span.size() == usize{img.width} * usize{img.height} * kRgbaBytesPerPixel;
}

[[nodiscard]] bool HasVisibleAlpha(const sim::RenderImage& img) noexcept {
    if (!ValidImage(img)) return false;
    const ByteSpan span = img.view.empty() ? ByteSpan{img.rgba.data(), img.rgba.size()} : img.view;
    for (usize i = 3u; i < span.size(); i += kRgbaBytesPerPixel) {
        if (static_cast<u8>(span[i]) > 0u) return true;
    }
    return false;
}

[[nodiscard]] bool IsWalkableArenaCell(const FieldMap& area, i32 cx, i32 cz) noexcept {
    if (cx < 0 || cz < 0 || static_cast<u32>(cx) >= area.width || static_cast<u32>(cz) >= area.height) return false;
    const usize idx = static_cast<usize>(cz) * area.width + static_cast<usize>(cx);
    if (idx >= area.cell_flags.size()) return false;
    if (area.cell_flags[idx] != CellFlags::None) return false;
    if (!area.tiles.empty() && idx < area.tiles.size() && area.tiles[idx] == 0u) return false;
    return true;
}

[[nodiscard]] i32 CountOpenArenaNeighborhood(const FieldMap& area, i32 cx, i32 cz, i32 radius) noexcept {
    i32 open = 0;
    for (i32 dz = -radius; dz <= radius; ++dz) {
        for (i32 dx = -radius; dx <= radius; ++dx) {
            if (IsWalkableArenaCell(area, cx + dx, cz + dz)) ++open;
        }
    }
    return open;
}

[[nodiscard]] Opt<Vec3> ComputeMyriaStarPlatformCenter(const FieldMap& area, f32 walk_cx, f32 walk_cz, f32 fallback_y,
                                                       bool has_walkable) noexcept {
    constexpr f32 kMaxFlatDeltaY = 0.35f;
    constexpr f32 kMinQuadArea = 0.05f;
    constexpr f32 kMaxDeckDistSq = 100.0f;
    constexpr f64 kMinTotalDeckArea = 0.5;

    if (!area.geometry.empty()) {
        const auto accumulate = [&](bool filter_near_walk) noexcept -> Opt<Vec3> {
            f64 sum_x = 0.0;
            f64 sum_y = 0.0;
            f64 sum_z = 0.0;
            f64 sum_area = 0.0;
            for (const auto& q : area.geometry) {
                if (q.semi_transparent) continue;
                f32 min_x = q.vertices[0].x;
                f32 max_x = q.vertices[0].x;
                f32 min_y = q.vertices[0].y;
                f32 max_y = q.vertices[0].y;
                f32 min_z = q.vertices[0].z;
                f32 max_z = q.vertices[0].z;
                f32 cx = 0.0f;
                f32 cy = 0.0f;
                f32 cz = 0.0f;
                for (const Vec3& v : q.vertices) {
                    min_x = std::min(min_x, v.x);
                    max_x = std::max(max_x, v.x);
                    min_y = std::min(min_y, v.y);
                    max_y = std::max(max_y, v.y);
                    min_z = std::min(min_z, v.z);
                    max_z = std::max(max_z, v.z);
                    cx += v.x;
                    cy += v.y;
                    cz += v.z;
                }
                cx *= 0.25f;
                cy *= 0.25f;
                cz *= 0.25f;
                if ((max_y - min_y) > kMaxFlatDeltaY) continue;
                const f32 area_xz = (max_x - min_x) * (max_z - min_z);
                if (area_xz < kMinQuadArea) continue;
                if (filter_near_walk) {
                    const f32 dx = cx - walk_cx;
                    const f32 dz = cz - walk_cz;
                    if (dx * dx + dz * dz > kMaxDeckDistSq) continue;
                }
                const f64 w = static_cast<f64>(area_xz);
                sum_x += static_cast<f64>(cx) * w;
                sum_y += static_cast<f64>(cy) * w;
                sum_z += static_cast<f64>(cz) * w;
                sum_area += w;
            }
            if (sum_area >= kMinTotalDeckArea) {
                return Vec3{static_cast<f32>(sum_x / sum_area), static_cast<f32>(sum_y / sum_area),
                            static_cast<f32>(sum_z / sum_area)};
            }
            return std::nullopt;
        };
        if (has_walkable) {
            if (const auto hit = accumulate(true)) return hit;
        }
        if (const auto hit = accumulate(false)) return hit;
    }

    if (!area.grid.empty() && area.width > 0u && area.height > 0u) {
        const usize n = std::min(area.grid.size(), usize{area.width} * area.height);
        f64 sum_x = 0.0;
        f64 sum_z = 0.0;
        usize count = 0u;
        for (usize idx = 0u; idx < n; ++idx) {
            if (area.grid[idx] == 0u) continue;
            sum_x += static_cast<f64>(idx % area.width) + 0.5;
            sum_z += static_cast<f64>(idx / area.width) + 0.5;
            ++count;
        }
        if (count > 0u) {
            const f32 gx = static_cast<f32>(sum_x / static_cast<f64>(count));
            const f32 gz = static_cast<f32>(sum_z / static_cast<f64>(count));
            const f32 gy = !area.corner_heights.empty()
                               ? SampleTerrainHeight(area.width, area.height, area.corner_heights, {gx, gz})
                               : fallback_y;
            return Vec3{gx, gy, gz};
        }
    }
    return std::nullopt;
}

[[nodiscard]] Vec3 ComputeSafeBattleArenaCenter(const FieldMap* area, const ReturnLocation& ret, bool is_boss,
                                                bool is_myria_arena) noexcept {
    Vec3 center = ret.valid ? ret.position : Vec3{kBattleCamCenter, 0.0f, kBattleCamCenter};
    if (area == nullptr || area->width == 0u || area->height == 0u ||
        area->cell_flags.size() < usize{area->width} * area->height) {
        return center;
    }
    const i32 cx = static_cast<i32>(std::floor(center.x));
    const i32 cz = static_cast<i32>(std::floor(center.z));
    const bool center_open =
        !is_myria_arena && IsWalkableArenaCell(*area, cx, cz) && CountOpenArenaNeighborhood(*area, cx, cz, 1) >= 6 &&
        (!is_boss || (IsWalkableArenaCell(*area, cx, cz - 2) && IsWalkableArenaCell(*area, cx, cz + 2)));
    if (center_open) {
        if (!area->corner_heights.empty()) {
            center.y = SampleTerrainHeight(area->width, area->height, area->corner_heights, {center.x, center.z});
        }
        return center;
    }

    f64 sum_x = 0.0;
    f64 sum_z = 0.0;
    usize walkable_count = 0u;
    for (u32 z = 0u; z < area->height; ++z) {
        for (u32 x = 0u; x < area->width; ++x) {
            if (!IsWalkableArenaCell(*area, static_cast<i32>(x), static_cast<i32>(z))) continue;
            sum_x += static_cast<f64>(x) + 0.5;
            sum_z += static_cast<f64>(z) + 0.5;
            ++walkable_count;
        }
    }
    const bool has_walkable = walkable_count > 0u;
    const f32 centroid_x = has_walkable ? static_cast<f32>(sum_x / static_cast<f64>(walkable_count)) : center.x;
    const f32 centroid_z = has_walkable ? static_cast<f32>(sum_z / static_cast<f64>(walkable_count)) : center.z;
    if (is_myria_arena) {
        // Anchor Myria's area198 star-platform battle squarely on the visual octagonal deck center
        // so Myria's back coils sit inside the star platform rather than overhanging the upper rim.
        if (const auto star_center =
                ComputeMyriaStarPlatformCenter(*area, centroid_x, centroid_z, center.y, has_walkable)) {
            return *star_center;
        }
    }
    if (!has_walkable) return center;
    const bool prefer_centroid =
        is_boss || cx <= 0 || cz <= 0 || static_cast<u32>(cx) >= area->width || static_cast<u32>(cz) >= area->height;
    const f32 ref_x = prefer_centroid ? centroid_x : center.x;
    const f32 ref_z = prefer_centroid ? centroid_z : center.z;

    i32 best_score = -1;
    f32 best_dist2 = std::numeric_limits<f32>::max();
    i32 best_x = static_cast<i32>(centroid_x);
    i32 best_z = static_cast<i32>(centroid_z);
    for (u32 z = 0u; z < area->height; ++z) {
        for (u32 x = 0u; x < area->width; ++x) {
            const i32 ix = static_cast<i32>(x);
            const i32 iz = static_cast<i32>(z);
            if (!IsWalkableArenaCell(*area, ix, iz)) continue;
            i32 score = CountOpenArenaNeighborhood(*area, ix, iz, 2);
            if (IsWalkableArenaCell(*area, ix, iz - 2) && IsWalkableArenaCell(*area, ix, iz + 2)) score += 6;
            const f32 dx = (static_cast<f32>(x) + 0.5f) - ref_x;
            const f32 dz = (static_cast<f32>(z) + 0.5f) - ref_z;
            const f32 d2 = dx * dx + dz * dz;
            if (score > best_score || (score == best_score && d2 < best_dist2)) {
                best_score = score;
                best_dist2 = d2;
                best_x = ix;
                best_z = iz;
            }
        }
    }
    const f32 out_x = static_cast<f32>(best_x) + 0.5f;
    const f32 out_z = static_cast<f32>(best_z) + 0.5f;
    const f32 out_y = !area->corner_heights.empty()
                          ? SampleTerrainHeight(area->width, area->height, area->corner_heights, {out_x, out_z})
                          : center.y;
    return {out_x, out_y, out_z};
}

void EnsureSpellVfxTexturesUploaded(const sdk::HostServiceTable* services, const story::PsxPrimEmitter& emitter,
                                    RenderScratch& scratch) {
    if (!sdk::SupportsRender(services) || services->render->upload_texture == nullptr) return;
    constexpr u32 kTexDim = 32u;
    constexpr u64 kSparkleRangeLo = 0x5000u;
    constexpr u64 kSparkleRangeHi = 0x6000u;
    constexpr u64 kSpellAuraRangeLo = 0xB000u;
    constexpr u64 kSpellAuraRangeHi = 0xB500u;
    constexpr u64 kDragonRangeLo = 0xD000u;
    constexpr u64 kDragonRangeHi = 0xE000u;
    constexpr u64 kProceduralStampBase = 0x5F17'0000'0000'0000ULL;

    for (const auto& prim : emitter.Primitives()) {
        const u64 tid = prim.texture_id;
        if (tid == 0u) continue;
        const bool is_sparkle = (tid >= kSparkleRangeLo && tid < kSparkleRangeHi);
        const bool is_aura = (tid >= kSpellAuraRangeLo && tid < kSpellAuraRangeHi);
        const bool is_dragon = (tid >= kDragonRangeLo && tid < kDragonRangeHi);
        if (!is_sparkle && !is_aura && !is_dragon) continue;
        const u64 stamp = kProceduralStampBase ^ tid;
        if (const auto it = scratch.uploaded_stamps.find(tid); it != scratch.uploaded_stamps.end()) continue;

        std::array<u8, usize{kTexDim} * kTexDim * kRgbaBytesPerPixel> pixels{};
        const f32 half = static_cast<f32>(kTexDim) * 0.5f;
        for (u32 y = 0u; y < kTexDim; ++y) {
            for (u32 x = 0u; x < kTexDim; ++x) {
                const f32 nx = (static_cast<f32>(x) + 0.5f - half) / half;
                const f32 ny = (static_cast<f32>(y) + 0.5f - half) / half;
                const f32 r = std::sqrt(nx * nx + ny * ny);
                f32 intensity = 0.0f;
                if (is_sparkle) {
                    const f32 cross = std::exp(-std::abs(nx) * 8.5f) * std::max(0.0f, 1.0f - std::abs(ny)) +
                                      std::exp(-std::abs(ny) * 8.5f) * std::max(0.0f, 1.0f - std::abs(nx));
                    const f32 diag = std::exp(-std::abs(nx + ny) * 9.0f) * std::max(0.0f, 1.0f - r) * 0.35f +
                                     std::exp(-std::abs(nx - ny) * 9.0f) * std::max(0.0f, 1.0f - r) * 0.35f;
                    const f32 core = std::exp(-r * r * 7.5f);
                    intensity = std::clamp(core + cross * 0.85f + diag, 0.0f, 1.0f);
                } else if (is_dragon) {
                    const f32 outer_ring = std::exp(-std::pow((r - 0.72f) * 6.5f, 2.0f));
                    const f32 inner_ring = std::exp(-std::pow((r - 0.36f) * 7.0f, 2.0f));
                    const f32 angle = std::atan2(ny, nx);
                    const f32 spikes = (0.5f + 0.5f * std::cos(angle * 6.0f)) * std::max(0.0f, 1.0f - r);
                    intensity = std::clamp(outer_ring + inner_ring * 0.85f + spikes * 0.65f, 0.0f, 1.0f);
                } else {
                    const f32 core = std::exp(-r * r * 4.5f);
                    const f32 ring = std::exp(-std::pow((r - 0.68f) * 5.5f, 2.0f));
                    intensity = std::clamp(core * 0.95f + ring * 0.75f, 0.0f, 1.0f);
                }
                const f32 edge_fade = std::clamp(1.0f - std::max(0.0f, (r - 0.85f) / 0.15f), 0.0f, 1.0f);
                const f32 a = std::clamp(intensity * edge_fade, 0.0f, 1.0f);
                const u8 rgb = static_cast<u8>(std::clamp(static_cast<i32>(200.0f + 55.0f * intensity), 0, 255));
                const u8 alpha_u8 = static_cast<u8>(std::clamp(static_cast<i32>(a * 255.0f), 0, 255));
                const usize off = (usize{y} * kTexDim + x) * kRgbaBytesPerPixel;
                pixels[off + 0u] = rgb;
                pixels[off + 1u] = rgb;
                pixels[off + 2u] = rgb;
                pixels[off + 3u] = alpha_u8;
            }
        }
        const sdk::TextureUpload tex{tid, kTexDim, kTexDim, pixels.data(), pixels.size(), true};
        if (services->render->upload_texture(services->host, &tex)) {
            scratch.uploaded_stamps[tid] = stamp;
        }
    }
}

[[nodiscard]] Vec3 ComputeBattleEnemyWorldPos(const FieldMap* area, Vec3 arena_center, usize index, usize total_enemies,
                                              bool is_acting, bool is_myria_arena = false) noexcept {
    const f32 half_span = 0.5f * static_cast<f32>(total_enemies > 0u ? total_enemies - 1u : 0u);
    const f32 ex = arena_center.x + (static_cast<f32>(index) - half_span) * kBattleEnemySpacingX;
    const f32 base_z = is_myria_arena ? kMyriaEnemyOffsetZ : kBattleEnemyOffsetZ;
    const f32 ez = arena_center.z - base_z + (is_acting ? kBattleLungeOffset : 0.0f);
    f32 ey = (area != nullptr && !area->corner_heights.empty())
                 ? SampleTerrainHeight(area->width, area->height, area->corner_heights, {ex, ez})
                 : arena_center.y;
    if (is_myria_arena && std::isfinite(arena_center.y)) ey = std::max(ey, arena_center.y);
    return {ex, ey, ez};
}

[[nodiscard]] Vec3 ComputeBattlePartyWorldPos(const FieldMap* area, Vec3 arena_center, battle::FormationId formation,
                                              usize index, usize total_party, bool is_acting,
                                              bool is_myria_arena = false) noexcept {
    constexpr f32 kPartyArcStepX = 1.35f;
    constexpr f32 kPartyArcStepZ = -0.95f;
    constexpr f32 kPartyArcCurveZ = 0.14f;
    constexpr f32 kPartyFormOffsetXScale = 0.35f;
    constexpr f32 kPartyFormOffsetZScale = 0.25f;
    constexpr f32 kMyriaPartySpacingScale = 0.85f;
    constexpr f32 kExpandedPartyBaseSpan = 3.45f;

    const auto& layout = battle::CombatResolver::FormationSpec(formation);
    const f32 half_span = 0.5f * static_cast<f32>(total_party > 0u ? total_party - 1u : 0u);
    const f32 slot_offset = static_cast<f32>(index) - half_span;
    f32 spacing_scale =
        total_party > battle::kClassicPartySlots ? (kExpandedPartyBaseSpan / static_cast<f32>(total_party)) : 1.0f;
    if (is_myria_arena) spacing_scale *= kMyriaPartySpacingScale;

    // Spread party slots along the isometric screen-horizontal diagonal (+X, -Z) with a subtle
    // concave battle arc so 3-hero parties (Ryu/Nina/Rei) stand clearly separated with zero overlap.
    const f32 base_z = is_myria_arena ? kMyriaPartyOffsetZ : kBattlePartyOffsetZ;
    const f32 px = arena_center.x + slot_offset * kPartyArcStepX * spacing_scale +
                   layout.MemberOffsetX(index) * kPartyFormOffsetXScale * spacing_scale;
    const f32 pz = arena_center.z + base_z + slot_offset * kPartyArcStepZ * spacing_scale +
                   slot_offset * slot_offset * kPartyArcCurveZ * spacing_scale +
                   layout.MemberOffsetZ(index) * kPartyFormOffsetZScale * spacing_scale -
                   (is_acting ? kBattleLungeOffset : 0.0f);
    f32 py = (area != nullptr && !area->corner_heights.empty())
                 ? SampleTerrainHeight(area->width, area->height, area->corner_heights, {px, pz})
                 : arena_center.y;
    if (is_myria_arena && std::isfinite(arena_center.y)) py = std::max(py, arena_center.y);
    return {px, py, pz};
}

[[nodiscard]] Opt<Vec3> ResolveBattleActorWorldPos(const FieldMap* area, Vec3 arena_center, const BattleScene& battle,
                                                   BattlerId id, bool is_myria_arena = false) noexcept {
    for (usize i = 0u; i < battle.allies.size(); ++i) {
        if (battle.allies[i] == id) {
            return ComputeBattlePartyWorldPos(area, arena_center, battle.formation, i, battle.allies.size(), false,
                                              is_myria_arena);
        }
    }
    for (usize i = 0u; i < battle.enemies.size(); ++i) {
        if (battle.enemies[i] == id) {
            return ComputeBattleEnemyWorldPos(area, arena_center, i, battle.enemy_defs.size(), false, is_myria_arena);
        }
    }
    return std::nullopt;
}

[[nodiscard]] bool ProjectWorldToLogical320x240(const field::FieldCamera& cam, Vec3 world_pos, u32 viewport_w,
                                                u32 viewport_h, Vec2& out_logical) noexcept {
    constexpr f32 kMinProjectDepth = 0.1f;
    constexpr f32 kLogicalEdgePad = 8.0f;
    constexpr f32 kRefAspect = 4.0f / 3.0f;
    const Vec3 eye = cam.EyePosition();
    const Vec3 fwd = math::Normalize(cam.Target() - eye);
    const Vec3 right = math::Normalize(math::Cross(fwd, Vec3{0.0f, 1.0f, 0.0f}));
    const Vec3 up = math::Cross(right, fwd);
    const Vec3 rel = world_pos - eye;
    const f32 vx = math::Dot(rel, right);
    const f32 vy = math::Dot(rel, up);
    const f32 vz = math::Dot(rel, fwd);
    if (vz <= kMinProjectDepth) return false;
    const f32 focal = field::FieldCamera::kRetailFocalLength;
    const f32 aspect = static_cast<f32>(std::max(1u, viewport_w)) / static_cast<f32>(std::max(1u, viewport_h));
    const f32 focal_x = aspect >= kRefAspect ? (focal / aspect) : (focal / kRefAspect);
    const f32 focal_y = aspect >= kRefAspect ? focal : (focal_x * aspect);
    const f32 norm_x = 0.5f + 0.5f * (vx / vz) * focal_x;
    const f32 norm_y = 0.5f - 0.5f * (vy / vz) * focal_y;
    const auto canvas = ui::UICanvas::MakeCanvas(viewport_w, viewport_h);
    const f32 sx = canvas.W(1.0f);
    const f32 sy = canvas.H(1.0f);
    const f32 inv_w = sx > 1e-5f ? (1.0f / sx) : 0.0f;
    const f32 inv_h = sy > 1e-5f ? (1.0f / sy) : 0.0f;
    out_logical.x = std::clamp((norm_x - canvas.X(0.0f)) * inv_w, kLogicalEdgePad, kLogicalScreenW - kLogicalEdgePad);
    out_logical.y = std::clamp((norm_y - canvas.Y(0.0f)) * inv_h, kLogicalEdgePad, kLogicalScreenH - kLogicalEdgePad);
    return true;
}

[[nodiscard]] Vec3 ComputeDynamicBattleCameraTarget(const FieldMap* area, Vec3 arena_center, const BattleScene& battle,
                                                    u32 tick, bool is_myria_arena) noexcept {
    constexpr f32 kTargetBias = 0.30f;
    constexpr f32 kExecuteMidBias = 0.45f;
    constexpr f32 kShakeAmp = 0.14f;
    constexpr f32 kVictoryCamOffsetZ = 0.8f;
    Vec3 cam_target = arena_center;
    if (battle.phase == BattlePhase::Execute) {
        const auto a_pos = ResolveBattleActorWorldPos(area, arena_center, battle, battle.exec_actor, is_myria_arena);
        const auto t_pos = ResolveBattleActorWorldPos(area, arena_center, battle, battle.exec_target, is_myria_arena);
        if (a_pos.has_value() && t_pos.has_value()) {
            const Vec3 mid = (*a_pos + *t_pos) * 0.5f;
            cam_target = arena_center + (mid - arena_center) * kExecuteMidBias;
        }
        if (battle.hurt_flash_ticks > 0u) cam_target.x += ((tick & 1u) == 0u ? 1.0f : -1.0f) * kShakeAmp;
    } else if (IsBattleCommandPhase(battle.phase) && battle.ring.Layer() == battle::RingLayer::TargetSelect &&
               !battle.ring.TargetAll()) {
        if (const auto t_pos =
                ResolveBattleActorWorldPos(area, arena_center, battle, battle.ring.SelectedTarget(), is_myria_arena)) {
            cam_target = arena_center + (*t_pos - arena_center) * kTargetBias;
        }
    } else if (battle.phase == BattlePhase::Victory) {
        cam_target.z += kVictoryCamOffsetZ;
    }
    return cam_target;
}

struct SampledAnimFrame {
    const sim::RenderImage* image = nullptr;
    u32 sprite_id = 0u;
    u8 clip_id = kAnimClipStatic;
    u16 frame_idx = 0u;
};

[[nodiscard]] constexpr u64 MakeBattleAnimTextureId(u32 kind, u32 sprite_id, u8 clip_id, u16 frame_idx,
                                                    u8 generation) noexcept {
    return kAnimFrameTexNamespace | ((u64{kind} & kAnimTexKindMask) << kAnimTexKindShift) |
           ((u64{sprite_id} & kAnimTexSpriteMask) << kAnimTexSpriteShift) |
           ((u64{clip_id} & kAnimTexClipMask) << kAnimTexClipShift) |
           ((u64{frame_idx} & kAnimTexFrameMask) << kAnimTexFrameShift) | (u64{generation} & kAnimTexGenMask);
}

[[nodiscard]] u8 ContentGenerationTag(const GameContent& content) noexcept {
    const u64 h = ankerl::unordered_dense::hash<u64>{}(static_cast<u64>(reinterpret_cast<uptr>(&content)) ^
                                                       (u64{content.enemies.size()} << 16u) ^
                                                       u64{content.party_animations.size()});
    return static_cast<u8>(h & kAnimTexGenMask);
}

[[nodiscard]] SampledAnimFrame TrySampleEnemySpriteId(const GameContent& content, u32 sprite_id, bool is_acting,
                                                      u32 anim_tick) noexcept {
    if (sprite_id < content.enemy_animations.size()) {
        const auto& anim = content.enemy_animations[sprite_id];
        const auto& primary = is_acting ? anim.attack : anim.idle;
        if (const sim::RenderImage* img = primary.Sample(anim_tick); img != nullptr && HasVisibleAlpha(*img)) {
            return {img, sprite_id, is_acting ? kAnimClipAttack : kAnimClipIdle,
                    static_cast<u16>(img - primary.frames.data())};
        }
        if (is_acting) {
            if (const sim::RenderImage* img = anim.idle.Sample(anim_tick); img != nullptr && HasVisibleAlpha(*img)) {
                return {img, sprite_id, kAnimClipIdle, static_cast<u16>(img - anim.idle.frames.data())};
            }
        }
    }
    if (sprite_id < content.enemies.size() && HasVisibleAlpha(content.enemies[sprite_id])) {
        return {&content.enemies[sprite_id], sprite_id, kAnimClipStatic, 0u};
    }
    return {};
}

[[nodiscard]] SampledAnimFrame SampleBattleEnemyFrame(const GameContent& content, u32 sprite_id, u32 special_id,
                                                      u32 enemy_id, StrView name, usize slot_idx, bool is_acting,
                                                      u32 anim_tick) noexcept {
    if (sprite_id != 0u) {
        if (const auto hit = TrySampleEnemySpriteId(content, sprite_id, is_acting, anim_tick); hit.image != nullptr) {
            return hit;
        }
    }
    for (const auto& cat : content.enemy_catalog) {
        const bool match_special = (special_id != 0u && cat.special_id == special_id);
        const bool match_name = (!name.empty() && cat.name == name);
        const bool match_id = (enemy_id != 0u && cat.id == enemy_id);
        if (!match_special && !match_name && !match_id) continue;
        if (const auto hit = TrySampleEnemySpriteId(content, cat.sprite_id, is_acting, anim_tick);
            hit.image != nullptr) {
            return hit;
        }
    }
    for (const u32 cand : std::array<u32, 3u>{sprite_id, special_id, enemy_id}) {
        if (const auto hit = TrySampleEnemySpriteId(content, cand, is_acting, anim_tick); hit.image != nullptr) {
            return hit;
        }
    }
    const usize seed = static_cast<usize>(special_id != 0u ? special_id : enemy_id) + slot_idx;
    if (!content.enemy_animations.empty()) {
        const usize n = content.enemy_animations.size();
        for (usize step = 0u; step < n; ++step) {
            const u32 sid = static_cast<u32>((seed + step) % n);
            if (const auto hit = TrySampleEnemySpriteId(content, sid, is_acting, anim_tick); hit.image != nullptr) {
                return hit;
            }
        }
    }
    if (!content.enemies.empty()) {
        const usize n = content.enemies.size();
        for (usize step = 0u; step < n; ++step) {
            const u32 sid = static_cast<u32>((seed + step) % n);
            if (HasVisibleAlpha(content.enemies[sid])) {
                return {&content.enemies[sid], sid, kAnimClipStatic, 0u};
            }
        }
    }
    return {};
}

[[nodiscard]] sdk::ColorRGBA ResolveBattleTargetShimmer(u32 anim_tick) noexcept {
    constexpr f32 kShimmerSpeed = 0.28f;
    constexpr f32 kShimmerBoost = 0.72f;
    const f32 pulse = 0.5f + 0.5f * std::sin(static_cast<f32>(anim_tick) * kShimmerSpeed);
    const f32 lift = 1.0f + kShimmerBoost * pulse;
    return {lift, lift, lift, 1.0f};
}

[[nodiscard]] sdk::ColorRGBA ResolveBattleEnemyTint(bool alive, bool is_hurt, bool is_targeted, u8 death_ticks,
                                                    u32 anim_tick) noexcept {
    if (is_hurt) return kHurtFlashColor;
    if (!alive) {
        const f32 fade =
            1.0f - std::clamp(static_cast<f32>(death_ticks) / static_cast<f32>(kEnemyDeathDissolveTicks), 0.0f, 1.0f);
        constexpr f32 kDeathDissolveG = 0.38f;
        constexpr f32 kDeathDissolveB = 0.28f;
        return {1.0f, kDeathDissolveG, kDeathDissolveB, fade};
    }
    return is_targeted ? ResolveBattleTargetShimmer(anim_tick) : kWhiteColor;
}

f32 AppendBattleEnemies(const sdk::HostServiceTable* services, const GameContent& content, const FieldMap* area,
                        Vec3 arena_center, const BattleScene& battle, const story::boss::BossEncounter* boss_prog,
                        bool is_myria_arena, RenderScratch& scratch) {
    const u8 gen = ContentGenerationTag(content);
    scratch.sprites.reserve(scratch.sprites.size() + battle.enemy_defs.size() + 4u);
    scratch.draw_meta.reserve(scratch.draw_meta.size() + battle.enemy_defs.size() + 4u);

    // Map targetable boss parts onto enemy indices so mirror/script choreography stays synchronized.
    std::array<usize, story::boss::kMaxBossParts> enemy_to_boss_part{};
    enemy_to_boss_part.fill(story::boss::kMaxBossParts);
    if (boss_prog != nullptr) {
        usize eidx = 0u;
        for (usize pi = 0u; pi < boss_prog->part_count && pi < boss_prog->parts.size() &&
                            eidx < battle.enemy_defs.size() && eidx < enemy_to_boss_part.size();
             ++pi) {
            if (!boss_prog->parts[pi].targetable || boss_prog->parts[pi].overlay_layer) continue;
            enemy_to_boss_part[eidx++] = pi;
        }
    }

    f32 max_enemy_world_h = kBattleEnemySpriteSize;
    SampledAnimFrame primary_boss_sample{};
    Vec3 primary_boss_pos = ComputeBattleEnemyWorldPos(
        area, arena_center, 0u, std::max<usize>(1u, battle.enemy_defs.size()), false, is_myria_arena);

    for (usize i = 0u; i < battle.enemy_defs.size(); ++i) {
        const BattlerId eid = i < battle.enemies.size() ? battle.enemies[i] : kInvalidBattlerId;
        const auto* actor = battle.roster.Find(eid);
        const bool alive = (actor != nullptr && actor->vitals.Alive());
        const u8 death_ticks = i < battle.enemy_death_ticks.size() ? battle.enemy_death_ticks[i] : 0u;
        if (!alive && death_ticks >= kEnemyDeathDissolveTicks) continue;
        const bool is_acting =
            (battle.phase == BattlePhase::Execute && battle.exec_actor == eid && battle.exec_turn_ticks > 0u);
        const bool is_hurt = (battle.hurt_flash_entity == eid && battle.hurt_flash_ticks > 0u);
        const bool is_targeted = (!battle.targeting_allies && battle.ring.Layer() == battle::RingLayer::TargetSelect &&
                                  (battle.ring.TargetAll() || battle.ring.SelectedTarget() == eid));
        const auto& def = battle.enemy_defs[i];
        const SampledAnimFrame sampled = SampleBattleEnemyFrame(content, def.sprite_id, def.special_id, def.id,
                                                                def.name, i, is_acting, battle.anim_tick);
        if (sampled.image == nullptr) continue;
        const u64 tid = sampled.clip_id == kAnimClipStatic
                            ? (kEnemyTexBaseId + sampled.sprite_id)
                            : MakeBattleAnimTextureId(kAnimKindBattleEnemy, sampled.sprite_id, sampled.clip_id,
                                                      sampled.frame_idx, gen);
        UploadEnemyImageCached(services, scratch.uploaded_stamps, tid, *sampled.image);
        Vec3 epos =
            ComputeBattleEnemyWorldPos(area, arena_center, i, battle.enemy_defs.size(), is_acting, is_myria_arena);
        const f32 floor_y = std::isfinite(epos.y) ? epos.y : 0.0f;
        bool mirror_x = false;
        if (boss_prog != nullptr && i < enemy_to_boss_part.size() &&
            enemy_to_boss_part[i] < story::boss::kMaxBossParts) {
            const auto& pstate = battle.boss_ctx.parts[enemy_to_boss_part[i]];
            mirror_x = pstate.mirror;
            if (pstate.script_id != 0u) {
                epos.y +=
                    0.08f * std::sin(static_cast<f32>(battle.anim_tick) * 0.14f + static_cast<f32>(pstate.script_id));
            }
        }
        const sdk::Float2 world_sz =
            ComputeSpriteWorldSize(sampled.image, kBattleEnemySpriteSize, kBattleEnemySpriteSize);
        max_enemy_world_h = std::max(max_enemy_world_h, world_sz.y);
        if (i == 0u) {
            primary_boss_sample = sampled;
            primary_boss_pos = Vec3{epos.x, floor_y, epos.z};
        }
        scratch.sprites.push_back(
            sdk::SpriteDraw{{epos.x, epos.y, epos.z},
                            world_sz,
                            {0.5f, 1.0f},
                            {0.0f, 0.0f},
                            {1.0f, 1.0f},
                            ResolveBattleEnemyTint(alive, is_hurt, is_targeted, death_ticks, battle.anim_tick),
                            tid,
                            0u,
                            kSpriteLayer,
                            sdk::kBlendAlpha,
                            true,
                            false,
                            true,
                            mirror_x,
                            false});
        sdk::DrawMeta meta{};
        meta.struct_size = static_cast<u32>(sizeof(sdk::DrawMeta));
        constexpr u64 kBattleEnemyDrawIdTag = 1ULL << 60u;
        meta.draw_id = kBattleEnemyDrawIdTag | (u64{i} << 8u) | 1ULL;
        meta.render_class = static_cast<u8>(ENGINE_RENDER_CLASS_ACTOR);
        meta.flags = static_cast<u8>(ENGINE_DRAW_META_FLAG_NO_BLOOM | ENGINE_DRAW_META_FLAG_GROUNDED);
        meta.support_y = floor_y;
        scratch.draw_meta.push_back(meta);
    }

    // Myria (encounter 55 / enemy 181) already bakes Lower/Upper/Core into TryBuildMyriaIdle;
    // never double-compose her as duplicate extra sprites.
    const bool precomposited_myria = (boss_prog != nullptr && boss_prog->boss_id == 55u) ||
                                     std::ranges::any_of(battle.enemy_defs, [](const Enemy& e) noexcept {
                                         return e.id == 181u || e.special_id == 55u;
                                     });

    // Render non-targetable & overlay BossState::parts[i] (Gaist flame overlay, Angler lure, captive rigs).
    if (boss_prog != nullptr && !precomposited_myria && primary_boss_sample.image != nullptr) {
        usize extra_idx = 0u;
        for (usize pi = 0u; pi < boss_prog->part_count && pi < boss_prog->parts.size(); ++pi) {
            const auto& pdesc = boss_prog->parts[pi];
            if (pdesc.targetable && !pdesc.overlay_layer) continue;
            const auto& pstate = battle.boss_ctx.parts[pi];
            if (!pstate.alive) continue;
            const u32 part_id = static_cast<u32>(pstate.scene_record != 0u ? pstate.scene_record : battle.encounter_id);
            const SampledAnimFrame part_sample = SampleBattleEnemyFrame(content, 0u, battle.encounter_id, part_id,
                                                                        pdesc.name, pi, false, battle.anim_tick);
            // Never clone the primary boss body as a duplicate non-overlay part when no distinct part art exists.
            if (!pdesc.overlay_layer &&
                (part_sample.image == nullptr || part_sample.sprite_id == primary_boss_sample.sprite_id)) {
                continue;
            }
            const SampledAnimFrame& used = part_sample.image != nullptr ? part_sample : primary_boss_sample;
            const u64 tid =
                used.clip_id == kAnimClipStatic
                    ? (kEnemyTexBaseId + used.sprite_id)
                    : MakeBattleAnimTextureId(kAnimKindBattleEnemy, used.sprite_id, used.clip_id, used.frame_idx, gen);
            UploadEnemyImageCached(services, scratch.uploaded_stamps, tid, *used.image);
            const f32 side = (extra_idx % 2u == 0u) ? -1.0f : 1.0f;
            const f32 tier = static_cast<f32>(extra_idx / 2u + 1u);
            const f32 bob = 0.09f * std::sin(static_cast<f32>(battle.anim_tick) * 0.12f + static_cast<f32>(pi));
            const f32 part_x = primary_boss_pos.x + (pdesc.overlay_layer ? 0.0f : side * 1.15f * tier);
            const f32 part_z = primary_boss_pos.z + (pdesc.overlay_layer ? 0.12f : -0.15f);
            const f32 part_floor_y =
                (area != nullptr && !area->corner_heights.empty())
                    ? SampleTerrainHeight(area->width, area->height, area->corner_heights, {part_x, part_z})
                    : primary_boss_pos.y;
            const Vec3 ppos{part_x, part_floor_y + (pdesc.overlay_layer ? 0.18f : 0.12f) + bob, part_z};
            const f32 part_scale = pdesc.overlay_layer ? 1.15f : 0.95f;
            const sdk::Float2 sz = ComputeSpriteWorldSize(used.image, part_scale, part_scale);
            const sdk::ColorRGBA tint = pdesc.overlay_layer ? sdk::ColorRGBA{1.0f, 0.90f, 0.74f, 0.72f} : kWhiteColor;
            scratch.sprites.push_back(sdk::SpriteDraw{{ppos.x, ppos.y, ppos.z},
                                                      sz,
                                                      {0.5f, 1.0f},
                                                      {0.0f, 0.0f},
                                                      {1.0f, 1.0f},
                                                      tint,
                                                      tid,
                                                      0u,
                                                      kSpriteLayer,
                                                      pdesc.overlay_layer ? sdk::kBlendAdditive : sdk::kBlendAlpha,
                                                      true,
                                                      false,
                                                      true,
                                                      pstate.mirror,
                                                      false});
            sdk::DrawMeta meta{};
            meta.struct_size = static_cast<u32>(sizeof(sdk::DrawMeta));
            constexpr u64 kBattleBossPartDrawIdTag = (1ULL << 60u) | (1ULL << 58u);
            meta.draw_id = kBattleBossPartDrawIdTag | (u64{pi} << 8u) | 2ULL;
            // Emissive/effect overlays (e.g. Gaist flame overlay, Angler cast overlay) must never cast ground shadows.
            meta.render_class =
                static_cast<u8>(pdesc.overlay_layer ? ENGINE_RENDER_CLASS_EFFECT : ENGINE_RENDER_CLASS_ACTOR);
            meta.flags = static_cast<u8>(pdesc.overlay_layer
                                             ? ENGINE_DRAW_META_FLAG_NONE
                                             : (ENGINE_DRAW_META_FLAG_NO_BLOOM | ENGINE_DRAW_META_FLAG_GROUNDED));
            meta.support_y = std::isfinite(part_floor_y) ? part_floor_y : 0.0f;
            scratch.draw_meta.push_back(meta);
            ++extra_idx;
        }
    }
    return max_enemy_world_h;
}

[[nodiscard]] usize ResolveBattlePartySpriteSlot(const battle::BattleActor& actor, usize base_slot, bool adult_era,
                                                 bool whelp_solo) noexcept {
    if (actor.active_dragon.active) {
        if (actor.active_dragon.form == party::DragonSpliceId::TrueKaiser ||
            actor.active_dragon.form == party::DragonSpliceId::BerserkKaiser ||
            actor.active_dragon.form == party::DragonSpliceId::FailureKaiser) {
            return kKaiserDragonBattleSlot;
        }
        const auto form_idx = static_cast<usize>(actor.active_dragon.form);
        return (form_idx < kDragonBaseFormCount) ? (kDragonSpriteBaseSlot + form_idx)
                                                 : (kAltDragonSpriteBaseSlot + (form_idx % kDragonBaseFormCount));
    }
    if (whelp_solo && base_slot == 0u) return kWhelpBattleSpriteSlot;
    if (adult_era && base_slot == 0u) return kAdultRyuBattleSlot;
    if (adult_era && base_slot == 1u) return kAdultNinaBattleSlot;
    return kBattleSpriteBase + base_slot;
}

[[nodiscard]] SampledAnimFrame SampleBattlePartyFrame(const GameContent& content, usize battle_slot,
                                                      usize fallback_slot, bool attacking, u32 anim_tick) noexcept {
    const auto sample_anim = [&](usize idx) noexcept -> SampledAnimFrame {
        if (idx >= content.party_animations.size()) return {};
        const auto& anim = content.party_animations[idx];
        const auto& primary = attacking ? anim.attack : anim.idle;
        if (const sim::RenderImage* frame = primary.Sample(anim_tick); frame != nullptr && ValidImage(*frame)) {
            return {frame, static_cast<u32>(idx), attacking ? kAnimClipAttack : kAnimClipIdle,
                    static_cast<u16>(frame - primary.frames.data())};
        }
        if (attacking) {
            if (const sim::RenderImage* frame = anim.idle.Sample(anim_tick); frame != nullptr && ValidImage(*frame)) {
                return {frame, static_cast<u32>(idx), kAnimClipIdle, static_cast<u16>(frame - anim.idle.frames.data())};
            }
        }
        return {};
    };
    if (const auto sampled = sample_anim(battle_slot); sampled.image != nullptr) return sampled;
    if (battle_slot < content.sprites.size() && ValidImage(content.sprites[battle_slot])) {
        return {&content.sprites[battle_slot], static_cast<u32>(battle_slot), kAnimClipStatic, 0u};
    }
    if (const auto sampled = sample_anim(kBattleSpriteBase + fallback_slot); sampled.image != nullptr) return sampled;
    if (fallback_slot < content.sprites.size() && ValidImage(content.sprites[fallback_slot])) {
        return {&content.sprites[fallback_slot], static_cast<u32>(fallback_slot), kAnimClipStatic, 0u};
    }
    return {};
}

void AppendBattlePartySprites(const sdk::HostServiceTable* services, const GameContent& content, const FieldMap* area,
                              Vec3 arena_center, const BattleScene& battle, bool adult_era, bool whelp_solo,
                              bool is_myria_arena, RenderScratch& scratch) {
    constexpr f32 kBattlePartySpriteW = 1.2f;
    constexpr f32 kBattlePartySpriteH = 1.5f;
    const u8 gen = ContentGenerationTag(content);
    const usize count = battle.allies.size();
    scratch.sprites.reserve(scratch.sprites.size() + count);
    scratch.draw_meta.reserve(scratch.draw_meta.size() + count);
    for (usize i = 0u; i < count; ++i) {
        const BattlerId aid = battle.allies[i];
        const auto* actor = battle.roster.Find(aid);
        if (actor == nullptr) continue;
        const usize base_slot = ResolvePartySpriteSlot(actor->identity);
        const usize battle_slot = ResolveBattlePartySpriteSlot(*actor, base_slot, adult_era, whelp_solo);
        const bool is_acting =
            (battle.phase == BattlePhase::Execute && battle.exec_actor == aid && battle.exec_turn_ticks > 0u);
        const bool is_hurt = (battle.hurt_flash_entity == aid && battle.hurt_flash_ticks > 0u);
        const bool alive = actor->vitals.Alive();
        const SampledAnimFrame sampled =
            SampleBattlePartyFrame(content, battle_slot, base_slot, is_acting, battle.anim_tick);
        if (sampled.image == nullptr) continue;
        const u64 ptid = sampled.clip_id == kAnimClipStatic
                             ? (kSpriteTexBaseId + sampled.sprite_id)
                             : MakeBattleAnimTextureId(kAnimKindBattleParty, sampled.sprite_id, sampled.clip_id,
                                                       sampled.frame_idx, gen);
        UploadEnemyImageCached(services, scratch.uploaded_stamps, ptid, *sampled.image);
        const bool is_targeted = (battle.targeting_allies && battle.ring.Layer() == battle::RingLayer::TargetSelect &&
                                  (battle.ring.TargetAll() || battle.ring.SelectedTarget() == aid));
        sdk::ColorRGBA tint = kWhiteColor;
        if (!alive) {
            tint = kKoTintColor;
        } else if (is_hurt) {
            tint = kHurtFlashColor;
        } else if (is_targeted) {
            tint = ResolveBattleTargetShimmer(battle.anim_tick);
        } else if (actor->combatant.guarding) {
            tint = kGuardTintColor;
        }
        Vec3 ppos =
            ComputeBattlePartyWorldPos(area, arena_center, battle.formation, i, count, is_acting, is_myria_arena);
        if (is_hurt) {
            ppos.z += kBattleHurtRecoilZ;
            if (area != nullptr && !area->corner_heights.empty()) {
                ppos.y = SampleTerrainHeight(area->width, area->height, area->corner_heights, {ppos.x, ppos.z});
                if (is_myria_arena && std::isfinite(arena_center.y)) ppos.y = std::max(ppos.y, arena_center.y);
            }
        }
        const f32 floor_y = std::isfinite(ppos.y) ? ppos.y : 0.0f;
        if (battle.phase == BattlePhase::Victory && alive &&
            (battle.anim_tick % kVictoryHopPeriod) < kVictoryHopHalfPeriod) {
            ppos.y += kVictoryHopHeight;
        }
        scratch.sprites.push_back(
            sdk::SpriteDraw{{ppos.x, ppos.y, ppos.z},
                            ComputeSpriteWorldSize(sampled.image, kBattlePartySpriteW, kBattlePartySpriteH),
                            {0.5f, 1.0f},
                            {0.0f, 0.0f},
                            {1.0f, 1.0f},
                            tint,
                            ptid,
                            0u,
                            kSpriteLayer,
                            sdk::kBlendAlpha,
                            true,
                            false,
                            true,
                            false,
                            false});
        sdk::DrawMeta meta{};
        meta.struct_size = static_cast<u32>(sizeof(sdk::DrawMeta));
        constexpr u64 kBattlePartyDrawIdTag = (1ULL << 60u) | (1ULL << 59u);
        meta.draw_id = kBattlePartyDrawIdTag | (u64{i} << 8u) | 3ULL;
        meta.render_class = static_cast<u8>(ENGINE_RENDER_CLASS_ACTOR);
        meta.flags = static_cast<u8>(ENGINE_DRAW_META_FLAG_NO_BLOOM | ENGINE_DRAW_META_FLAG_GROUNDED);
        meta.support_y = floor_y;
        scratch.draw_meta.push_back(meta);
    }
}

void RenderProjectedBattleTargetCursors(const BattleScene& battle, const FieldMap* area, Vec3 arena_center,
                                        const field::FieldCamera& battle_cam, const ui::RetailUiPresenter& presenter,
                                        ui::UiDrawBatch& out, u32 tick, u32 viewport_w, u32 viewport_h,
                                        bool is_myria_arena) {
    constexpr f32 kCursorSizePx = 12.0f;
    constexpr f32 kCursorOffsetX = 18.0f;
    constexpr f32 kCursorHeightY = 0.85f;
    const auto canvas = ui::UICanvas::MakeCanvas(viewport_w, viewport_h);
    const auto draw_at = [&](BattlerId id) {
        Vec2 lpos{kBattleRingCenterX, kBattleRingCenterY};
        if (const auto wpos = ResolveBattleActorWorldPos(area, arena_center, battle, id, is_myria_arena)) {
            (void)ProjectWorldToLogical320x240(battle_cam, {wpos->x, wpos->y + kCursorHeightY, wpos->z}, viewport_w,
                                               viewport_h, lpos);
        }
        presenter.DrawHandCursor(out, canvas, lpos.x - kCursorOffsetX, lpos.y, kCursorSizePx, tick,
                                 ui::kDefaultCursorLayer);
    };
    const Span<const BattlerId> pool = battle.targeting_allies ? Span<const BattlerId>{battle.allies}
                                                               : Span<const BattlerId>{battle.living_enemy_pool};
    if (battle.ring.TargetAll()) {
        for (const BattlerId id : pool) {
            const auto* actor = battle.roster.Find(id);
            if (actor != nullptr && actor->vitals.Alive()) draw_at(id);
        }
        return;
    }
    if (const BattlerId selected = battle.ring.SelectedTarget(); selected.Valid()) draw_at(selected);
}

[[nodiscard]] StrView ResolvePartyStatusTag(const battle::BattleActor& actor) noexcept {
    if (actor.active_dragon.active) return "DRG";
    if (actor.ailments.mask != 0u) {
        if ((actor.ailments.mask & kBattleStatusSleeping) != 0u) return "SLP";
        if ((actor.ailments.mask & kBattleStatusParalyzed) != 0u) return "PRL";
        if ((actor.ailments.mask & kBattleStatusConfused) != 0u) return "CNF";
        if ((actor.ailments.mask & kBattleStatusBlind) != 0u) return "BLD";
        if ((actor.ailments.mask & kBattleStatusPoisoned) != 0u) return "PSN";
    }
    return {};
}

void BuildBattlePartyCards(const BattleScene& battle, usize active_actor_index,
                           ::core::SmallVector<battle::BattlePartyCardView, kBattlePartyCardInlineCap>& cards) {
    cards.clear();
    for (const BattlerId aid : battle.allies) {
        const auto* actor = battle.roster.Find(aid);
        if (actor == nullptr) continue;
        const usize slot = cards.size();
        battle::BattlePartyCardView c{};
        c.name = actor->identity.name[0] != '\0' ? StrView{actor->identity.name.data()} : StrView{"Ryu"};
        c.actor_id = actor->identity.character_id % kPortraitActorMod;
        c.hp = actor->vitals.hp;
        c.ap = actor->vitals.ap;
        c.max_hp = std::max<i64>(1, actor->stats.max_hp);
        c.max_ap = std::max<i64>(1, actor->stats.max_ap);
        c.guarding = actor->combatant.guarding;
        c.status_tag = ResolvePartyStatusTag(*actor);
        c.active_turn = (slot == active_actor_index);
        cards.push_back(c);
    }
}

[[nodiscard]] StrView ResolveBattleTargetBanner(const BattleScene& battle,
                                                Span<const battle::BattlePartyCardView> cards) noexcept {
    if (!battle.banner.empty()) return battle.banner;
    if (!IsBattleCommandPhase(battle.phase) || battle.ring.Layer() != battle::RingLayer::TargetSelect) return {};
    if (battle.ring.TargetAll()) return battle.targeting_allies ? "All Allies" : "All Enemies";
    if (battle.targeting_allies) {
        const usize idx = battle.ring.TargetCursor();
        return idx < cards.size() ? cards[idx].name : StrView{};
    }
    const BattlerId sel = battle.ring.SelectedTarget();
    for (usize i = 0u; i < battle.enemies.size() && i < battle.enemy_defs.size(); ++i) {
        if (battle.enemies[i] == sel) return battle.enemy_defs[i].name;
    }
    return {};
}

// Compact 2-row x 4-column party strip for expanded 4..7-hero parties.
// Occupies logical y = 188..236 so Command Ring ("Attack" <= y=142) and Victory Modal (y=60..162) never collide.
void RenderCompactMultiHeroPartyHud(const ui::RetailUiPresenter& presenter, ui::UiDrawBatch& out,
                                    Span<const battle::BattlePartyCardView> cards, ui::WindowSkin skin, u32 viewport_w,
                                    u32 viewport_h) {
    if (cards.empty() || !ui::ShouldRenderNativeUiScreen(1u << 1u)) return;
    constexpr usize kCols = 4u;
    constexpr f32 kCardW = 74.0f;
    constexpr f32 kCardH = 21.0f;
    constexpr f32 kGapX = 4.0f;
    constexpr f32 kGapY = 3.0f;
    constexpr f32 kStartX = 6.0f;
    constexpr f32 kStartY = 188.0f;
    constexpr f32 kFontPx = 6.5f;
    constexpr sdk::ColorRGBA kActiveNameColor{1.0f, 0.90f, 0.42f, 1.0f};
    constexpr sdk::ColorRGBA kHpFillColor{0.26f, 0.86f, 0.44f, 1.0f};
    constexpr sdk::ColorRGBA kLowHpFillColor{0.96f, 0.36f, 0.32f, 1.0f};

    const auto canvas = ui::UICanvas::MakeCanvas(viewport_w, viewport_h);
    const auto pal = ui::LookupSkinPalette(skin);
    for (usize i = 0u; i < cards.size(); ++i) {
        const usize row = i / kCols;
        const usize col = i % kCols;
        const f32 x = kStartX + static_cast<f32>(col) * (kCardW + kGapX);
        const f32 y = kStartY + static_cast<f32>(row) * (kCardH + kGapY);
        const ui::ChromeRect rect{x, y, kCardW, kCardH};
        presenter.DrawWindow(out, skin, canvas, rect, ui::kDefaultWindowLayer);

        const auto& c = cards[i];
        const sdk::ColorRGBA name_col = c.hp <= 0 ? kKoTintColor : (c.active_turn ? kActiveNameColor : pal.text);
        std::array<char, 64u> header_buf{};
        StrView header_view = c.name;
        if (!c.status_tag.empty()) {
            const auto hdr = std::format_to_n(header_buf.data(), header_buf.size(), "{} {}", c.name, c.status_tag);
            header_view = StrView{header_buf.data(), static_cast<usize>(hdr.out - header_buf.data())};
        }
        (void)presenter.DrawText(out, canvas, x + 4.0f, y + 2.0f, kFontPx, header_view, name_col, ui::kDefaultTextLayer,
                                 viewport_w, viewport_h);
        std::array<char, 48u> vitals_buf{};
        const auto vit = std::format_to_n(vitals_buf.data(), vitals_buf.size(), "H{} A{}", std::max<i64>(0, c.hp),
                                          std::max<i64>(0, c.ap));
        const StrView vitals_view{vitals_buf.data(), static_cast<usize>(vit.out - vitals_buf.data())};
        (void)presenter.DrawText(out, canvas, x + 4.0f, y + 10.0f, kFontPx, vitals_view, pal.text,
                                 ui::kDefaultTextLayer, viewport_w, viewport_h);
        const f32 hp_ratio = std::clamp(
            static_cast<f32>(std::max<i64>(0, c.hp)) / static_cast<f32>(std::max<i64>(1, c.max_hp)), 0.0f, 1.0f);
        const ui::ChromeRect bar{x + 4.0f, y + kCardH - 3.0f, kCardW - 8.0f, 2.0f};
        ui::RetailUiPresenter::DrawGauge(out, canvas, bar, hp_ratio, hp_ratio < 0.25f ? kLowHpFillColor : kHpFillColor,
                                         ui::kDefaultWindowLayer + 1u);
    }
}

// Classic 1..3-hero party strip used when any active party member displays a status/form tag (e.g. DRG)
// so the status badge never collides horizontally with the AP/HP column.
void RenderClassicStatusPartyHud(const ui::RetailUiPresenter& presenter, ui::UiDrawBatch& out,
                                 Span<const battle::BattlePartyCardView> cards, ui::WindowSkin skin, u32 viewport_w,
                                 u32 viewport_h) {
    if (cards.empty() || !ui::ShouldRenderNativeUiScreen(1u << 1u)) return;
    constexpr f32 kCardW = 92.0f;
    constexpr f32 kCardH = 24.0f;
    constexpr f32 kCardGap = 4.0f;
    constexpr f32 kCardY = 202.0f;
    constexpr f32 kCardStartX = 18.0f;
    constexpr f32 kNameFontPx = 7.0f;
    constexpr f32 kStatusFontPx = 6.0f;
    constexpr f32 kStatFontPx = 7.0f;
    constexpr f32 kStatOffsetX = 55.0f;
    constexpr f32 kGaugeW = 44.0f;
    constexpr sdk::ColorRGBA kActiveNameColor{1.0f, 0.90f, 0.42f, 1.0f};
    constexpr sdk::ColorRGBA kStatusBadgeColor{1.0f, 0.78f, 0.30f, 1.0f};
    constexpr sdk::ColorRGBA kHpFillColor{0.26f, 0.86f, 0.44f, 1.0f};
    constexpr sdk::ColorRGBA kLowHpFillColor{0.96f, 0.36f, 0.32f, 1.0f};
    constexpr sdk::ColorRGBA kApFillColor{0.30f, 0.74f, 0.98f, 1.0f};

    const auto canvas = ui::UICanvas::MakeCanvas(viewport_w, viewport_h);
    const auto pal = ui::LookupSkinPalette(skin);
    const usize count = std::min(cards.size(), battle::kClassicPartySlots);
    for (usize i = 0u; i < count; ++i) {
        const f32 cx = kCardStartX + static_cast<f32>(i) * (kCardW + kCardGap);
        const ui::ChromeRect rect{cx, kCardY, kCardW, kCardH};
        presenter.DrawWindow(out, skin, canvas, rect, ui::kDefaultWindowLayer);

        const auto& c = cards[i];
        const sdk::ColorRGBA name_col = c.hp <= 0 ? kKoTintColor : (c.active_turn ? kActiveNameColor : pal.text);
        (void)presenter.DrawText(out, canvas, cx + 4.0f, kCardY + 3.0f, kNameFontPx, c.name, name_col,
                                 ui::kDefaultTextLayer, viewport_w, viewport_h);
        if (!c.status_tag.empty()) {
            const f32 name_w = ui::MeasureProportionalTextPx(presenter.FontMetrics(), c.name, kNameFontPx);
            const f32 tag_x = std::clamp(cx + 4.0f + name_w + 4.0f, cx + 22.0f, cx + 33.0f);
            (void)presenter.DrawText(out, canvas, tag_x, kCardY + 4.0f, kStatusFontPx, c.status_tag, kStatusBadgeColor,
                                     ui::kDefaultTextLayer, viewport_w, viewport_h);
        }

        std::array<char, 24u> ap_buf{};
        const auto ap_fmt = std::format_to_n(ap_buf.data(), ap_buf.size(), "AP {}", std::max<i64>(0, c.ap));
        const StrView ap_view{ap_buf.data(), static_cast<usize>(ap_fmt.out - ap_buf.data())};
        (void)presenter.DrawText(out, canvas, cx + kStatOffsetX, kCardY + 3.0f, kStatFontPx, ap_view, pal.text,
                                 ui::kDefaultTextLayer, viewport_w, viewport_h);

        std::array<char, 24u> hp_buf{};
        const auto hp_fmt = std::format_to_n(hp_buf.data(), hp_buf.size(), "HP {}", std::max<i64>(0, c.hp));
        const StrView hp_view{hp_buf.data(), static_cast<usize>(hp_fmt.out - hp_buf.data())};
        (void)presenter.DrawText(out, canvas, cx + kStatOffsetX, kCardY + 12.0f, kStatFontPx, hp_view, pal.text,
                                 ui::kDefaultTextLayer, viewport_w, viewport_h);

        const f32 hp_ratio = std::clamp(
            static_cast<f32>(std::max<i64>(0, c.hp)) / static_cast<f32>(std::max<i64>(1, c.max_hp)), 0.0f, 1.0f);
        const f32 ap_ratio = std::clamp(
            static_cast<f32>(std::max<i64>(0, c.ap)) / static_cast<f32>(std::max<i64>(1, c.max_ap)), 0.0f, 1.0f);
        const ui::ChromeRect hp_bar{cx + 4.0f, kCardY + 15.0f, kGaugeW, 3.0f};
        const ui::ChromeRect ap_bar{cx + 4.0f, kCardY + 19.0f, kGaugeW, 2.0f};
        ui::RetailUiPresenter::DrawGauge(out, canvas, hp_bar, hp_ratio,
                                         hp_ratio < 0.25f ? kLowHpFillColor : kHpFillColor,
                                         ui::kDefaultWindowLayer + 1u);
        ui::RetailUiPresenter::DrawGauge(out, canvas, ap_bar, ap_ratio, kApFillColor, ui::kDefaultWindowLayer + 1u);
    }
}

[[nodiscard]] f32 EstimateMaxBattleEnemyWorldHeight(const GameContent* content, const BattleScene& battle) noexcept {
    f32 max_h = kBattleEnemySpriteSize;
    if (content == nullptr) return max_h;
    for (usize i = 0u; i < battle.enemy_defs.size(); ++i) {
        const BattlerId eid = i < battle.enemies.size() ? battle.enemies[i] : kInvalidBattlerId;
        const auto* actor = battle.roster.Find(eid);
        const bool alive = (actor != nullptr && actor->vitals.Alive());
        const u8 death_ticks = i < battle.enemy_death_ticks.size() ? battle.enemy_death_ticks[i] : 0u;
        if (!alive && death_ticks >= kEnemyDeathDissolveTicks) continue;
        const auto& def = battle.enemy_defs[i];
        const SampledAnimFrame sampled = SampleBattleEnemyFrame(*content, def.sprite_id, def.special_id, def.id,
                                                                def.name, i, false, battle.anim_tick);
        if (sampled.image == nullptr) continue;
        const sdk::Float2 sz = ComputeSpriteWorldSize(sampled.image, kBattleEnemySpriteSize, kBattleEnemySpriteSize);
        max_h = std::max(max_h, sz.y);
    }
    return max_h;
}

void RenderDefaultBossHpBar(const BattleScene& battle, const story::boss::BossEncounter* boss_prog,
                            const ui::RetailUiPresenter& presenter, ui::UiDrawBatch& out, ui::WindowSkin skin,
                            u32 viewport_w, u32 viewport_h, bool has_banner, bool has_toast) {
    if (!ui::ShouldRenderNativeUiScreen(1u << 1u)) return;
    i64 cur_hp = 0;
    i64 max_hp = 0;
    for (const BattlerId eid : battle.enemies) {
        const auto* actor = battle.roster.Find(eid);
        if (actor == nullptr) continue;
        cur_hp += std::max<i64>(0, actor->vitals.hp);
        max_hp += std::max<i64>(1, actor->stats.max_hp);
    }
    if (max_hp <= 0 || cur_hp <= 0) return;

    StrView name = (boss_prog != nullptr && !boss_prog->display_name.empty())
                       ? StrView{boss_prog->display_name}
                       : (!battle.enemy_defs.empty() ? StrView{battle.enemy_defs.front().name} : StrView{"Boss"});
    const auto canvas = ui::UICanvas::MakeCanvas(viewport_w, viewport_h);
    constexpr f32 kBossBoxYBanner = 39.0f;
    constexpr f32 kBossBoxYToast = 24.0f;
    constexpr f32 kBossBoxYTop = 6.0f;
    const f32 box_y = has_banner ? kBossBoxYBanner : (has_toast ? kBossBoxYToast : kBossBoxYTop);
    const ui::ChromeRect box{60.0f, box_y, 200.0f, 19.0f};
    const ui::ChromeRect gauge{66.0f, box_y + 12.0f, 188.0f, 4.0f};
    constexpr u32 kLayer = ui::kDefaultWindowLayer + 5u;
    const f32 ratio = std::clamp(static_cast<f32>(cur_hp) / static_cast<f32>(max_hp), 0.0f, 1.0f);
    presenter.DrawWindow(out, skin, canvas, box, kLayer);
    ui::RetailUiPresenter::DrawGauge(out, canvas, gauge, ratio, kHurtFlashColor, kLayer + 1u);
    std::array<char, 96u> label_buf{};
    const auto fmt = std::format_to_n(label_buf.data(), label_buf.size(), "{}   {} / {}", name, cur_hp, max_hp);
    const StrView label_view{label_buf.data(), static_cast<usize>(fmt.out - label_buf.data())};
    (void)presenter.DrawText(out, canvas, 66.0f, box_y + 3.0f, 7.5f, label_view, kWhiteColor, kLayer + 2u, viewport_w,
                             viewport_h);
}

} // namespace

f32 ComputeWideBossFramingShiftPx(u32 extra_cols, bool eligible) noexcept {
    constexpr f32 kShiftThresholdCols = 16.0f;
    constexpr f32 kMaxShiftPx = 22.0f;
    return eligible ? std::clamp(static_cast<f32>(extra_cols) - kShiftThresholdCols, 0.0f, kMaxShiftPx) : 0.0f;
}

void SceneHost::RenderBattleScene(const sdk::HostServiceTable* services, const BattleScene& battle, f64 alpha) const {
    constexpr f32 kBaseAspect4x3 = 4.0f / 3.0f;
    constexpr f32 kWideDeadzone = 1.025f;
    constexpr u32 kMaxWideExtraCols = 368u;
    constexpr f32 kPxToWorldX = 1.0f / 28.444444f;

    auto& render = m_render_subhost->scratch;
    auto& ui_presenter = m_render_subhost->ui_presenter;
    const auto* boss_prog = Bosses().Find(battle.encounter_id);
    const bool is_boss_fight =
        boss_prog != nullptr ||
        std::ranges::any_of(battle.enemy_defs, [](const Enemy& e) noexcept { return e.boss || e.special_id != 0u; });
    const bool is_myria_arena = (m_current_area_index == kMyriaFightAreaId) ||
                                (boss_prog != nullptr && boss_prog->boss_id == kMyriaBossId) ||
                                std::ranges::any_of(battle.enemy_defs, [](const Enemy& e) noexcept {
                                    return e.id == kMyriaEnemyId || e.special_id == kMyriaBossId;
                                });
    Vec3 arena_center = ComputeSafeBattleArenaCenter(m_current_area, m_return_location, is_boss_fight, is_myria_arena);
    const f32 aspect = static_cast<f32>(std::max(1u, m_viewport_w)) / static_cast<f32>(std::max(1u, m_viewport_h));
    u32 extra_cols = 0u;
    if (aspect > kBaseAspect4x3 * kWideDeadzone) {
        const f64 raw = std::round(160.0 * (static_cast<f64>(aspect) / static_cast<f64>(kBaseAspect4x3) - 1.0));
        extra_cols =
            static_cast<u32>(std::clamp<i64>(std::isfinite(raw) ? static_cast<i64>(raw) : 0, 0, kMaxWideExtraCols));
    }
    const bool boss_framing_eligible = (battle.scripted || is_boss_fight) && battle.enemy_defs.size() == 1u;
    const f32 boss_shift_px = ComputeWideBossFramingShiftPx(extra_cols, boss_framing_eligible);
    const f32 max_enemy_world_h = EstimateMaxBattleEnemyWorldHeight(m_content, battle);

    Vec3 cam_target = ComputeDynamicBattleCameraTarget(m_current_area, arena_center, battle,
                                                       static_cast<u32>(m_tick_count), is_myria_arena);
    if (boss_shift_px != 0.0f) {
        // Shift camera target rather than world arena_center so rendered actors and spell targets stay 1:1 aligned.
        cam_target.x -= boss_shift_px * kPxToWorldX;
    }
    constexpr f32 kTallEnemyThreshold = 2.2f;
    if (is_boss_fight || max_enemy_world_h > kTallEnemyThreshold) {
        // Shift target strictly along the isometric camera-up basis (-0.354, +0.865, -0.354) so tall bosses
        // (e.g. Gaist, Dragon Zombie, Myria) frame cleanly below the Boss HP bar with zero horizontal drift
        // while keeping party actors and shadows above the Party HUD.
        constexpr f32 kCamUpXZ = 0.354f;
        constexpr f32 kCamUpY = 0.865f;
        const f32 tall_extra = std::clamp(max_enemy_world_h - 2.0f, 0.0f, 2.5f);
        const f32 lift_up = (is_boss_fight ? 0.90f : 0.35f) + tall_extra * 0.38f;
        cam_target.x -= lift_up * kCamUpXZ;
        cam_target.y += lift_up * kCamUpY;
        cam_target.z -= lift_up * kCamUpXZ;
    }

    field::FieldCamera battle_cam{};
    battle_cam.Reset(cam_target);
    if (m_current_area != nullptr) {
        RenderFieldAreaGeometry(services, *m_current_area, m_current_area_index, battle_cam, nullptr, true, alpha);
    } else {
        render.meshes.clear();
        render.draw_meta.clear();
    }
    EnsureSpellVfxTexturesUploaded(services, battle.vfx_emitter, render);
    FlushEmitterAndSubmitMeshes(services, battle.vfx_emitter, render);
    if (sdk::SupportsRender(services) && m_content != nullptr) {
        const bool adult_era = m_active_scenario_id >= story::Id(story::Chapter::AdultTimeskip);
        const bool whelp = m_active_scenario_id == story::Id(story::Chapter::DaunaMine) && m_roster.ActiveCount() <= 1u;
        (void)AppendBattleEnemies(services, *m_content, m_current_area, arena_center, battle, boss_prog, is_myria_arena,
                                  render);
        AppendBattlePartySprites(services, *m_content, m_current_area, arena_center, battle, adult_era, whelp,
                                 is_myria_arena, render);
    }

    render.ui_batch.Clear();
    const ui::WindowSkin skin = ActiveWindowSkin();
    const u32 tick = static_cast<u32>(m_tick_count);
    ::core::SmallVector<battle::BattlePartyCardView, kBattlePartyCardInlineCap> cards{};
    BuildBattlePartyCards(battle, battle.active_actor_index, cards);
    const bool use_compact_party_hud = cards.size() > battle::kClassicPartySlots;
    const bool has_any_status_tag =
        std::ranges::any_of(cards, [](const battle::BattlePartyCardView& c) noexcept { return !c.status_tag.empty(); });
    const bool use_custom_party_hud = use_compact_party_hud || has_any_status_tag;
    const f32 ring_cy = use_compact_party_hud ? 86.0f : kBattleRingCenterY;
    if (IsBattleCommandPhase(battle.phase) && !battle.submenu_open) {
        if (battle.ring.Layer() == battle::RingLayer::TargetSelect) {
            RenderProjectedBattleTargetCursors(battle, m_current_area, arena_center, battle_cam, ui_presenter,
                                               render.ui_batch, tick, m_viewport_w, m_viewport_h, is_myria_arena);
        } else {
            ui::RenderCommandRing(battle.ring, ui_presenter, render.ui_batch, kBattleRingCenterX, ring_cy, skin, tick,
                                  m_viewport_w, m_viewport_h);
        }
    }

    constexpr usize kMaxBattlePopups = 16u;
    std::array<battle::BattleDamagePopup, kMaxBattlePopups> popup_views{};
    const usize popup_count = std::min(battle.popups.size(), popup_views.size());
    for (usize i = 0u; i < popup_count; ++i) {
        popup_views[i] = battle.popups[i].popup;
        if (const auto wpos = ResolveBattleActorWorldPos(m_current_area, arena_center, battle, battle.popups[i].target,
                                                         is_myria_arena)) {
            Vec2 lpos{};
            if (ProjectWorldToLogical320x240(battle_cam, {wpos->x, wpos->y + kPopupHeadHeight, wpos->z}, m_viewport_w,
                                             m_viewport_h, lpos)) {
                const f32 t = std::min(1.0f, static_cast<f32>(battle.popups[i].age_ticks) / kPopupBounceDuration);
                popup_views[i].logical_x = lpos.x;
                popup_views[i].logical_y = lpos.y - std::sin(t * math::kPi) * kPopupBounceHeightPx;
            }
        }
    }

    const usize total_entries = battle.submenu_entries.size();
    const usize win_start =
        battle.submenu_cursor >= kBattleSubmenuPageSize ? (battle.submenu_cursor - kBattleSubmenuPageSize + 1u) : 0u;
    const usize win_len =
        win_start < total_entries ? std::min<usize>(kBattleSubmenuPageSize, total_entries - win_start) : 0u;

    const Span<const battle::BattlePartyCardView> all_cards{cards.data(), cards.size()};
    battle::BattleHudView hud_view{};
    hud_view.party = use_custom_party_hud ? Span<const battle::BattlePartyCardView>{} : all_cards;
    hud_view.popups = Span<const battle::BattleDamagePopup>{popup_views.data(), popup_count};
    hud_view.banner = ResolveBattleTargetBanner(battle, all_cards);
    hud_view.submenu.open = battle.submenu_open;
    hud_view.submenu.title = battle.submenu_title;
    hud_view.submenu.entries =
        win_len > 0u ? Span<const StrView>{battle.submenu_entries.data() + win_start, win_len} : Span<const StrView>{};
    hud_view.submenu.selected_index = battle.submenu_cursor >= win_start ? (battle.submenu_cursor - win_start) : 0u;
    ui::RenderBattleHud(ui_presenter, render.ui_batch, hud_view, skin, tick, m_viewport_w, m_viewport_h);
    if (use_compact_party_hud) {
        RenderCompactMultiHeroPartyHud(ui_presenter, render.ui_batch, all_cards, skin, m_viewport_w, m_viewport_h);
    } else if (has_any_status_tag) {
        RenderClassicStatusPartyHud(ui_presenter, render.ui_batch, all_cards, skin, m_viewport_w, m_viewport_h);
    }
    if (is_boss_fight && !m_enhanced.vanilla_caps && !m_enhanced.show_boss_hp_bar &&
        battle.phase != BattlePhase::Victory && battle.phase != BattlePhase::Defeat) {
        const bool has_toast = m_toast.Active() && BuildCurrentOverlayPlan(false).allow_gameplay_notices;
        RenderDefaultBossHpBar(battle, boss_prog, ui_presenter, render.ui_batch, skin, m_viewport_w, m_viewport_h,
                               !hud_view.banner.empty(), has_toast);
    }
    RenderBattleOverlayWindows(battle, m_content, ui_presenter, render.ui_batch, skin, m_viewport_w, m_viewport_h);
    AppendScenePhaseHudOverlays(render.ui_batch);

    MergeUiBatch(render.ui_batch, render);
    render.chrome.clear_color = kBattleClearColor;
    Submit2DAndSprites(services, render, m_fade);
}

} // namespace bof3::scene
