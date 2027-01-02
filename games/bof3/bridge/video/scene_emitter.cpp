#include "games/bof3/bridge/video/scene_emitter.hpp"

#include <bof3/view/field_fixtures.hpp>
#include <bof3/view/spell_visuals.hpp>
#include <engine/core/hash.hpp>
#include <engine/core/math/primitives_3d.hpp>
#include <engine/core/quad_geometry.hpp>

#include "games/bof3/bridge/ext/hook_bridge.hpp"
#include "games/bof3/bridge/scene/biome_lighting.hpp"
#include "games/bof3/bridge/scene/scene_hooks.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <numbers>
#include <span>

namespace bof3::bridge {
namespace {

using ::core::f32;
using ::core::i16;
using ::core::i32;
using ::core::i64;
using ::core::u16;
using ::core::u32;
using ::core::u64;
using ::core::u8;
using ::core::usize;

constexpr u64 kDynamicMeshDrawIdTag = 1ULL << 61u;
constexpr u64 kDrawIdPayloadMask = (1ULL << 60u) - 1ULL;
constexpr f32 kStandard4x3Aspect = 4.0f / 3.0f;
constexpr f32 kWidescreenDeadzone = 1.025f;
constexpr f32 kCameraDistance = 1.0f;
constexpr f32 kCameraFocal = 2.0f;
constexpr f32 kCameraNear = 0.05f;
constexpr f32 kCameraFar = 100.0f;
constexpr f32 kMaxVertPlusVfovRad = 2.0f * std::numbers::pi_v<f32> / 3.0f;
constexpr f32 kMinDepthNdc = 0.05f;
constexpr f32 kMaxDepthNdc = 0.95f;
constexpr f32 kPsxNearZ = 512.0f;
constexpr f32 kPsxFarZ = 16384.0f;
constexpr u32 kLayerWorld = 3u;
constexpr u32 kAbrMask = 3u;
constexpr f32 kMinCameraPitch = 1e-4f;
constexpr f32 kNearPlaneMargin = 1e-3f;
constexpr u16 kKyrie = 105u;
constexpr u32 kLayerInactive = 10u;
constexpr u32 kLayerGameUi = 11u;
constexpr u32 kLayerBackdrop = 1u;
constexpr u32 kVfxCueKindStatusAura = 2u;
constexpr u32 kAuraOwnerKeyMask28 = 0x0FFF'FFFFu;
using visuals::kReservedSpellMotif;
using visuals::kRetailAbilityCount;
using visuals::kSpellVisualRecipes;
using visuals::SpellVisualRecipe;

[[nodiscard]] f32 DeriveStableAuraPhase(u32 identity) noexcept {
    const u64 h =
        ::core::Fnv1a64MixU64(::core::kFnv1a64OffsetBasis, static_cast<u64>(identity) ^ 0x9E3779B97F4A7C15ULL);
    constexpr u64 kPhaseMask = 0x00FF'FFFFULL;
    constexpr double kInvPhaseRange = 1.0 / (kPhaseMask + 1u);
    return static_cast<f32>((static_cast<double>(h & kPhaseMask) * kInvPhaseRange) * (2.0 * std::numbers::pi));
}

[[nodiscard]] u32 PackStatusAuraFlags(u32 rgb24, u8 kind, bool is_enemy) noexcept {
    constexpr u32 kColorMask = 0x00FF'FFFFu;
    constexpr u32 kKindMask = 0x0Fu;
    constexpr u32 kKindShift = 24u;
    constexpr u32 kEnemyFlag = 1u << 28u;
    return (rgb24 & kColorMask) | ((static_cast<u32>(kind) & kKindMask) << kKindShift) | (is_enemy ? kEnemyFlag : 0u);
}

[[nodiscard]] constexpr u64 ShadowOwner(const RecordedPrim& prim) noexcept;

// The socket atlas is in native pose units. Project both the strip and its protected
// regions at the owner's current size before testing against opaque outline texels.
[[nodiscard]] bool ProjectAuraPose(sdk::AuraSample& sample, const TailoredAuraBuildInput& pose, f32 height,
                                   f32 lift) noexcept {
    constexpr usize kLast = 3u;
    constexpr f32 kMaxProjectionError = 12.0f;
    sample = BuildTailoredAuraSample(pose);
    if (sample.layer[0].radiance[kLast] == 0.0f && sample.layer[1].radiance[kLast] == 0.0f) return false;
    const f32 scale = std::clamp(height / std::max(6.0f, -sample.guard[0][1]), 0.5f, 4.0f);
    for (auto& guard : sample.guard) {
        for (auto& point : guard) point *= scale;
        guard[1] -= lift;
        guard[kLast] -= lift;
    }
    for (auto& layer : sample.layer) {
        if (layer.radiance[kLast] == 0.0f) continue;
        auto& strip = layer.segment;
        const f32 centre = -height * layer.band[0] - lift;
        const f32 half_span = (strip[kLast] - strip[1]) * 0.5f * scale;
        strip[0] *= scale;
        strip[1] = centre - half_span;
        strip[2] *= scale;
        strip[kLast] = centre + half_span;
        layer.shape[2] = std::min(kMaxProjectionError, layer.shape[2] * scale);
    }
    return true;
}

struct LiveEffectCentroid {
    f32 x = 0.0f;
    f32 y = 0.0f;
    f32 view_z = 0.0f;
    bool valid = false;
};

struct ClipVert {
    f32 x = 0.0f;
    f32 y = 0.0f;
    f32 z = 0.0f;
};

constexpr usize kClippedVertexCapacity = 16u;
constexpr u8 kQuadVertices = ::core::kQuadVertexCount;
constexpr u8 kTriangleVertices = 3u;

[[nodiscard]] usize ClipPolyToRect(std::array<ClipVert, kClippedVertexCapacity>& pts, usize count, f32 x0, f32 x1,
                                   f32 y0, f32 y1) noexcept {
    if (count == 2u) {
        // Liang-Barsky segment clip against [x0, x1] x [y0, y1].
        f32 t0 = 0.0f;
        f32 t1 = 1.0f;
        const f32 dx = pts[1].x - pts[0].x;
        const f32 dy = pts[1].y - pts[0].y;
        const std::array<std::pair<f32, f32>, 4u> edges{
            {{-dx, pts[0].x - x0}, {dx, x1 - pts[0].x}, {-dy, pts[0].y - y0}, {dy, y1 - pts[0].y}}};
        for (const auto& [p, q] : edges) {
            if (p == 0.0f) {
                if (q < 0.0f) return 0u;
            } else {
                const f32 r = q / p;
                if (p < 0.0f) {
                    if (r > t1) return 0u;
                    t0 = std::max(t0, r);
                } else {
                    if (r < t0) return 0u;
                    t1 = std::min(t1, r);
                }
            }
        }
        const ClipVert a = pts[0];
        const ClipVert b = pts[1];
        pts[0] = {a.x + t0 * dx, a.y + t0 * dy, a.z + t0 * (b.z - a.z)};
        pts[1] = {a.x + t1 * dx, a.y + t1 * dy, a.z + t1 * (b.z - a.z)};
        return 2u;
    }

    // Sutherland-Hodgman polygon clip against [x0, x1] x [y0, y1].
    std::array<ClipVert, kClippedVertexCapacity> tmp{};
    const auto clip_edge = [&](auto&& inside, auto&& intersect) noexcept {
        usize out_n = 0u;
        if (count == 0u) return;
        ClipVert prev = pts[count - 1u];
        bool prev_in = inside(prev);
        for (usize i = 0u; i < count; ++i) {
            const ClipVert cur = pts[i];
            const bool cur_in = inside(cur);
            if (cur_in) {
                if (!prev_in && out_n < tmp.size()) tmp[out_n++] = intersect(prev, cur);
                if (out_n < tmp.size()) tmp[out_n++] = cur;
            } else if (prev_in && out_n < tmp.size()) {
                tmp[out_n++] = intersect(prev, cur);
            }
            prev = cur;
            prev_in = cur_in;
        }
        count = out_n;
        for (usize i = 0u; i < count; ++i) pts[i] = tmp[i];
    };
    const auto lerp_v = [](const ClipVert& a, const ClipVert& b, f32 t) noexcept -> ClipVert {
        return {a.x + t * (b.x - a.x), a.y + t * (b.y - a.y), a.z + t * (b.z - a.z)};
    };
    clip_edge([&](const ClipVert& v) noexcept { return v.x >= x0; },
              [&](const ClipVert& a, const ClipVert& b) noexcept { return lerp_v(a, b, (x0 - a.x) / (b.x - a.x)); });
    clip_edge([&](const ClipVert& v) noexcept { return v.x <= x1; },
              [&](const ClipVert& a, const ClipVert& b) noexcept { return lerp_v(a, b, (x1 - a.x) / (b.x - a.x)); });
    clip_edge([&](const ClipVert& v) noexcept { return v.y >= y0; },
              [&](const ClipVert& a, const ClipVert& b) noexcept { return lerp_v(a, b, (y0 - a.y) / (b.y - a.y)); });
    clip_edge([&](const ClipVert& v) noexcept { return v.y <= y1; },
              [&](const ClipVert& a, const ClipVert& b) noexcept { return lerp_v(a, b, (y1 - a.y) / (b.y - a.y)); });
    return count;
}

[[nodiscard]] bool IsLiveBattleEffectPrim(const RecordedPrim& p, usize vertex_count) noexcept {
    if (p.vertex_count < 2u || p.vertex_count > kQuadVertices ||
        static_cast<usize>(p.first_vertex) + p.vertex_count > vertex_count) {
        return false;
    }
    const u32 abr = (static_cast<u32>(p.tpage) >> 5u) & 3u;
    const bool is_ui_additive_fx = p.bucket == psx::DrawBucket::GameUI && !p.textured && p.semi && abr == 1u;
    return p.bucket == psx::DrawBucket::Effect || p.bucket == psx::DrawBucket::EffectFront || is_ui_additive_fx ||
           (p.semi && abr == 1u && p.bucket != psx::DrawBucket::GameUI && p.bucket != psx::DrawBucket::TopFade &&
            p.bucket != psx::DrawBucket::Backdrop);
}

struct EffectClipBounds {
    f32 x0, x1, y0, y1;
};

struct EffectWeight {
    f32 x = 0.0f;
    f32 y = 0.0f;
    f32 z = 0.0f;
    f32 w = 0.0f;
};

void AccumulateClippedEffectPrim(const DisplayPageBuffer& page, const RecordedPrim& p, EffectClipBounds bounds,
                                 EffectWeight& sum) noexcept {
    std::array<ClipVert, kClippedVertexCapacity> poly{};
    for (u8 i = 0u; i < p.vertex_count; ++i) {
        const auto& v = page.vertices[static_cast<usize>(p.first_vertex) + i];
        poly[i] = {v.x, v.y, v.view_z};
    }
    // PS1 quad vertex order is TL, TR, BL, BR (Z-order); reorder to perimeter TL, TR, BR, BL before clipping.
    if (p.vertex_count == kQuadVertices) std::swap(poly[2], poly[kQuadVertices - 1u]);
    const usize clipped_n = ClipPolyToRect(poly, p.vertex_count, bounds.x0, bounds.x1, bounds.y0, bounds.y1);
    if (clipped_n < 2u) return;

    f32 cx = 0.0f;
    f32 cy = 0.0f;
    f32 cz = 0.0f;
    f32 min_x = poly[0].x;
    f32 max_x = min_x;
    f32 min_y = poly[0].y;
    f32 max_y = min_y;
    for (usize i = 0u; i < clipped_n; ++i) {
        cx += poly[i].x;
        cy += poly[i].y;
        cz += poly[i].z;
        min_x = std::min(min_x, poly[i].x);
        max_x = std::max(max_x, poly[i].x);
        min_y = std::min(min_y, poly[i].y);
        max_y = std::max(max_y, poly[i].y);
    }
    // Skip full-screen flash quads so the centroid tracks the localized spell core/arc/beam.
    constexpr f32 kFlashWidth = 260.0f;
    constexpr f32 kFlashHeight = 180.0f;
    if ((max_x - min_x) > kFlashWidth && (max_y - min_y) > kFlashHeight) return;
    const f32 inv_n = 1.0f / static_cast<f32>(clipped_n);
    const f32 area_w = std::clamp((max_x - min_x) * (max_y - min_y), 4.0f, 4096.0f);
    sum.x += (cx * inv_n) * area_w;
    sum.y += (cy * inv_n) * area_w;
    sum.z += (cz * inv_n) * area_w;
    sum.w += area_w;
}

[[nodiscard]] LiveEffectCentroid MeasureLiveBattleEffectCentroid(const DisplayPageBuffer& page, f32 clip_x0,
                                                                 f32 clip_x1, f32 clip_y0, f32 clip_y1) noexcept {
    const EffectClipBounds bounds{clip_x0, clip_x1, clip_y0, clip_y1};
    EffectWeight sum{};
    for (const RecordedPrim& p : page.prims) {
        if (!IsLiveBattleEffectPrim(p, page.vertices.size())) continue;
        AccumulateClippedEffectPrim(page, p, bounds, sum);
    }
    if (sum.w <= 0.0f) return {};
    return LiveEffectCentroid{.x = sum.x / sum.w, .y = sum.y / sum.w, .view_z = sum.z / sum.w, .valid = true};
}

[[nodiscard]] constexpr u8 MapAbrToBlend(u32 abr) noexcept {
    constexpr std::array<u8, 4u> kMap{sdk::kBlendAlpha, sdk::kBlendAdditive, sdk::kBlendSubtractive,
                                      sdk::kBlendQuarterAdditive};
    return kMap[abr & kAbrMask];
}

// Vertex alpha factor for PS1 semi-transparent ABR modes (0: 0.5*B+0.5*F, 1: B+F, 2: B-F, 3: B+0.25*F).
// Note: BlendMode::QuarterAdditive applies the 0.25x factor in ApplyBlendColor, so mesh draws pass 1.0f
// while sprite metadata (fade_alpha) uses SemiAbrEffectiveAlpha directly to avoid double-scaling to 0.0625f.
[[nodiscard]] constexpr f32 SemiVertexAlpha(u32 abr) noexcept {
    return (abr & kAbrMask) == 0u ? 0.5f : 1.0f;
}

[[nodiscard]] constexpr f32 SemiAbrEffectiveAlpha(u32 abr) noexcept {
    constexpr std::array<f32, 4u> kAlpha{0.5f, 1.0f, 1.0f, 0.25f};
    return kAlpha[abr & kAbrMask];
}

// The punctuation and its additive fade share a single row of the field sprite atlas.
// Composite both below dialogue but after world lighting so neither feeds bloom or indirect light.
[[nodiscard]] bool IsFieldReaction(const RecordedPrim& prim, const DisplayPageBuffer& page) noexcept {
    constexpr u16 kMarkPage = 0x8B;
    constexpr u16 kFadePage = 0xAB;
    constexpr u16 kReactionPalette = 0x7C40;
    if (prim.bucket != psx::DrawBucket::EffectFront || prim.clut != kReactionPalette ||
        prim.tpage != (prim.semi ? kFadePage : kMarkPage) || !prim.textured || !prim.owner_sprite ||
        prim.vertex_count != kQuadVertices || !page.has_field_env)
        return false;
    const auto& env = page.field_env;
    if (env.region == SceneBattle || env.region == SceneOutdoorBattle || env.battle_visual_flags != 0u) return false;

    // GP0 sprite UVs give exclusive right and bottom edges.
    const auto vertices = std::span{page.vertices}.subspan(prim.first_vertex, prim.vertex_count);
    return std::ranges::all_of(vertices, [](const RecordedVertex& v) {
        constexpr f32 kStripRight = 48.0f;
        constexpr f32 kStripTop = 224.0f;
        constexpr f32 kStripBottom = 232.0f;
        return v.u >= 0.0f && v.u <= kStripRight && (v.v == kStripTop || v.v == kStripBottom);
    });
}

[[nodiscard]] constexpr u32 LayerForPrimitive(psx::DrawBucket bucket, psx::SceneLayer scene_layer) noexcept {
    constexpr std::array<u32, 8u> kBucketLayers{15u, kLayerGameUi, 6u, 5u, 4u, 3u, 2u, 1u};
    const auto idx = static_cast<usize>(bucket);
    if (idx < kBucketLayers.size()) return kBucketLayers[idx];
    if (scene_layer == psx::SceneLayer::Overlay) return kLayerGameUi;
    return scene_layer == psx::SceneLayer::World ? kLayerWorld : kLayerInactive;
}

[[nodiscard]] constexpr bool SameScissor(const sdk::ScissorRect& a, const sdk::ScissorRect& b) noexcept {
    if (a.enabled != b.enabled) return false;
    return !a.enabled || (a.x == b.x && a.y == b.y && a.w == b.w && a.h == b.h);
}

// Opaque world terrain, raised props, and actors write receiver depth for the cascaded sun shadows.
// Depth testing stays off so the retail GP0 painter's order resolves coplanar decals and sprites; the
// depth buffer then holds the frontmost painted surface. Backdrops, UI, effects and every
// semi-transparent pass never write depth, and vanilla (no HD lighting) never writes depth at all.
[[nodiscard]] constexpr bool WritesSceneDepth(u32 layer, u8 blend, bool semi_flag, const sdk::DrawMeta& meta,
                                              bool hd_lighting) noexcept {
    if (!hd_lighting || semi_flag || blend != sdk::kBlendAlpha || layer == kLayerBackdrop || layer >= kLayerInactive) {
        return false;
    }
    const auto render_class = static_cast<sdk::RenderClass>(meta.render_class);
    return render_class == sdk::RenderClass::Terrain || render_class == sdk::RenderClass::RaisedProp ||
           render_class == sdk::RenderClass::Actor || render_class == sdk::RenderClass::Water;
}

[[nodiscard]] constexpr bool SameMetaClass(const sdk::DrawMeta& a, const sdk::DrawMeta& b) noexcept {
    if (a.render_class != b.render_class || a.flags != b.flags || a.reserved != b.reserved) return false;
    if ((a.flags & contract::kDrawMetaFlagScreenSupport) != 0u) {
        return a.draw_id == b.draw_id && a.support_y == b.support_y;
    }
    if (a.render_class == static_cast<u8>(sdk::RenderClass::Actor)) {
        return a.draw_id == b.draw_id && std::fabs(a.support_y - b.support_y) < 0.5f;
    }
    return true;
}

// Model owners identify the object in the upper word and the individual face in the lower word.
// Tile walls have no object identity. They block shadows and never become freestanding casters.
[[nodiscard]] constexpr u64 ShadowOwner(const RecordedPrim& prim) noexcept {
    if (prim.shadow_root != 0u) return prim.shadow_root;
    constexpr u64 kModelOwnerMask = 0xFFFF'FFFF'0000'0000ULL;
    return prim.owner_raised ? prim.owner_name & kModelOwnerMask : prim.owner_name;
}

bool VisibleSupportRow(const VramTextureCache& vram, const RecordedPrim& p, const RecordedVertex* v,
                       const std::optional<VramTextureCache::IndexedCell>& indexed, i32 width, f32 tex_y) {
    if (indexed && tex_y >= 0.f && tex_y < kPageDim) {
        const auto start = static_cast<i32>(std::min(v[0].u, v[1].u));
        for (i32 x = start; x < start + width; ++x) {
            const auto index = indexed->Index(x, static_cast<i32>(tex_y));
            if (!p.painted_shadow.Contains(index) && indexed->Color(index) != 0u) return true;
        }
        return false;
    }
    for (i32 x = 0; x < width; ++x) {
        const f32 tex_x = std::lerp(v[0].u, v[1].u, (static_cast<f32>(x) + 0.5f) / static_cast<f32>(width));
        if (vram.SampleTexelRgb555(p.tpage, p.clut, p.twin, tex_x, tex_y, p.painted_shadow) != 0u) return true;
    }
    return false;
}

void ExtendSupport(const VramTextureCache& vram, const DisplayPageBuffer& page, const RecordedPrim& p, f32& row) {
    const auto* v = page.vertices.data() + p.first_vertex;
    // An animation pivot can lie inside the torso or below the boots. Follow the
    // lowest visible texel across cells, including mirrored UVs and palette holes.
    constexpr u8 kCellCorners = 4u;
    if (!p.textured || p.vertex_count != kCellCorners || v[2].y <= row || v[2].y <= v[0].y || v[0].y != v[1].y ||
        v[2].y != v[kCellCorners - 1u].y)
        return;
    const f32 width = std::abs(v[1].u - v[0].u);
    const f32 height = std::abs(v[2].v - v[0].v);
    const bool valid_extent = width >= 1.0f && width <= kVramW && height >= 1.0f && height <= kVramH;
    if (!valid_extent) return;
    const auto w = static_cast<i32>(width);
    const auto h = static_cast<i32>(height);
    const f32 step = (v[2].y - v[0].y) / static_cast<f32>(h);
    const auto left = std::min(v[0].u, v[1].u);
    const auto indexed = vram.Indexed(p.tpage, p.clut, p.twin, left, std::max(v[0].u, v[1].u));
    for (i32 iy = h - 1; iy >= 0; --iy) {
        const f32 bottom = v[0].y + static_cast<f32>(iy + 1) * step;
        if (bottom <= row) break;
        const f32 t = (static_cast<f32>(iy) + 0.5f) / static_cast<f32>(h);
        const f32 tex_y = std::lerp(v[0].v, v[2].v, t);
        if (VisibleSupportRow(vram, p, v, indexed, w, tex_y)) {
            row = bottom;
            return;
        }
    }
}

struct CameraFocals {
    f32 half_focal_x = 1.0f;
    f32 half_focal_y = 1.0f;
};

struct BridgeCameraBasis {
    sdk::Float3 eye{0.0f, 0.0f, kCameraDistance};
    sdk::Float3 right{1.0f, 0.0f, 0.0f};
    sdk::Float3 up{0.0f, 1.0f, 0.0f};
    sdk::Float3 forward{0.0f, 0.0f, -1.0f};
};

// Matches engine/client/render/display_layout.cpp ResolveSceneCameraFocals exactly.
[[nodiscard]] CameraFocals ComputeCameraHalfFocals(f32 focal, f32 render_aspect) noexcept {
    const f32 aspect = (std::isfinite(render_aspect) && render_aspect > 0.0f) ? render_aspect : kStandard4x3Aspect;
    if (aspect >= kStandard4x3Aspect) return {0.5f * (focal / aspect), 0.5f * focal};
    const f32 focal_y = std::max((focal / kStandard4x3Aspect) * aspect, 1.0f / std::tan(0.5f * kMaxVertPlusVfovRad));
    return {0.5f * (focal_y / aspect), 0.5f * focal_y};
}

// Matches renderer_world_scene.cpp BuildCameraBasis for downward pitch_rad around +X.
[[nodiscard]] BridgeCameraBasis BuildBridgeCameraBasis(f32 pitch_rad) noexcept {
    if (!(pitch_rad > kMinCameraPitch)) return {};
    const f32 c = std::cos(pitch_rad);
    const f32 s = std::sin(pitch_rad);
    const sdk::Float3 forward{0.0f, -s, -c};
    return BridgeCameraBasis{
        .eye = {0.0f, s * kCameraDistance, c * kCameraDistance},
        .right = {1.0f, 0.0f, 0.0f},
        .up = {0.0f, c, -s},
        .forward = forward,
    };
}

[[nodiscard]] f32 CameraDepth(f32 depth_ndc) noexcept {
    const f32 d = std::clamp(depth_ndc, kMinDepthNdc, kMaxDepthNdc);
    const f32 denom = std::max(1e-4f, 1.0f - (d * ((kCameraFar - kCameraNear) / kCameraFar)));
    return std::clamp(kCameraNear / denom, kCameraNear + kNearPlaneMargin, kCameraFar - 1.0f);
}

// Inverts renderer_world_scene.cpp WorldToCameraSpace + ProjectCameraSpacePoint exactly so vertices
// round-trip to (sx, sy, depth_ndc) with 0-pixel error while preserving a horizontal ground plane.
[[nodiscard]] sdk::Float3 WorldAtDepth(f32 sx, f32 sy, f32 cam_z, const CameraFocals& focals,
                                       const BridgeCameraBasis& basis) noexcept {
    const f32 cx = (sx - 0.5f) * cam_z / std::max(1e-5f, focals.half_focal_x);
    const f32 cy = (0.5f - sy) * cam_z / std::max(1e-5f, focals.half_focal_y);
    return {
        basis.eye.x + basis.right.x * cx + basis.up.x * cy + basis.forward.x * cam_z,
        basis.eye.y + basis.right.y * cx + basis.up.y * cy + basis.forward.y * cam_z,
        basis.eye.z + basis.right.z * cx + basis.up.z * cy + basis.forward.z * cam_z,
    };
}

[[nodiscard]] sdk::Float3 UnprojectScreenToWorld(f32 sx, f32 sy, f32 depth_ndc, const CameraFocals& focals,
                                                 const BridgeCameraBasis& basis) noexcept {
    return WorldAtDepth(sx, sy, CameraDepth(depth_ndc), focals, basis);
}

[[nodiscard]] f32 MapViewZToDepthNdc(f32 view_z, f32 fallback_ndc) noexcept {
    if (!(view_z > 0.0f) || !std::isfinite(view_z)) return fallback_ndc;
    const f32 clamped = std::clamp(view_z, kPsxNearZ, kPsxFarZ);
    const f32 t = (1.0f - (kPsxNearZ / clamped)) / (1.0f - (kPsxNearZ / kPsxFarZ));
    return std::clamp(kMinDepthNdc + t * (kMaxDepthNdc - kMinDepthNdc), kMinDepthNdc, kMaxDepthNdc);
}

[[nodiscard]] sdk::ColorRGBA ElementLightColor(u16 element_mask) noexcept {
    static constexpr std::array<std::pair<u16, sdk::ColorRGBA>, 6u> kElemColors{{
        {0x01u, {1.0f, 0.45f, 0.15f, 1.0f}},
        {0x02u, {0.35f, 0.78f, 1.0f, 1.0f}},
        {0x04u, {1.0f, 0.90f, 0.30f, 1.0f}},
        {0x08u, {0.42f, 0.95f, 0.55f, 1.0f}},
        {0x10u, {0.82f, 0.65f, 0.35f, 1.0f}},
        {0x20u, {0.95f, 0.95f, 1.0f, 1.0f}},
    }};
    for (const auto& [mask, col] : kElemColors) {
        if ((element_mask & mask) != 0u) return col;
    }
    constexpr sdk::ColorRGBA kFallbackLight{0.75f, 0.55f, 1.0f, 1.0f};
    return kFallbackLight;
}

[[nodiscard]] sdk::CameraView MakeScreenCamera(u64 cut_epoch, bool allow_widescreen, f32 pitch_rad = 0.0f) noexcept {
    const f32 half = -0.5f * pitch_rad;
    sdk::CameraView cam{.rotation = {0.0f, 0.0f, 0.0f, 1.0f},
                        .distance = kCameraDistance,
                        .focal_length = kCameraFocal,
                        .near_plane = kCameraNear,
                        .far_plane = kCameraFar,
                        .cut_epoch = cut_epoch,
                        .allow_widescreen = allow_widescreen};
    if (pitch_rad > kMinCameraPitch) {
        cam.rotation = {std::sin(half), 0.0f, 0.0f, std::cos(half)};
    }
    return cam;
}

[[nodiscard]] sdk::SceneEnvironment MakeNeutralEnv(sdk::ColorRGBA clear = {0.0f, 0.0f, 0.0f, 1.0f}) noexcept {
    return sdk::SceneEnvironment{.clear_color = clear,
                                 .ambient_color = {1.0f, 1.0f, 1.0f, 1.0f},
                                 .sun_direction = {0.0f, -1.0f, 0.0f},
                                 .sun_color = {1.0f, 1.0f, 1.0f, 1.0f},
                                 .tonemap = sdk::kTonemapOriginal,
                                 .interior = true,
                                 .hd_lighting = false};
}

[[nodiscard]] sdk::SpriteDraw MakeScreenQuadSprite(f32 x, f32 w, u64 tex_id, u32 layer) noexcept {
    return sdk::SpriteDraw{.position = {x, 0.0f, 0.0f},
                           .size = {w, 1.0f},
                           .uv_max = {1.0f, 1.0f},
                           .color = {1.0f, 1.0f, 1.0f, 1.0f},
                           .texture_id = tex_id,
                           .layer = layer,
                           .blend = sdk::kBlendAlpha};
}

} // namespace

struct PageProjection {
    i32 base_w, base_h;
    f32 base_wf, base_hf;
    u32 scissor_w, vh;
    bool wide_viewport, widescreen_active, force_4x3;
    f32 wide_margin, vis_w;
    CameraFocals focals;
    BridgeCameraBasis cam_basis;
    f32 pitch;
    u32 vw;
};

namespace {
void AdvanceCameraEpoch(const EmitFrameContext& ctx) {
    const auto& page = ctx.page;
    if (page.has_field_env &&
        (page.field_env.area_id != ctx.last_area_id || page.field_env.region != ctx.last_region)) {
        ctx.last_area_id = page.field_env.area_id;
        ctx.last_region = page.field_env.region;
        ++ctx.warp_epoch;
        ++ctx.camera_cut_epoch;
    }
}

u32 VisibleDocumentMask(const sdk::HostServiceTable& services, const EnhancementPolicy& policy) {
    if (!policy.rmlui_overlay || !engine_supports_replaced_ui_screens(&services)) return 0u;
    return services.ui->get_replaced_ui_screens_mask(services.host);
}

struct PrimBounds {
    f32 min_lx, min_ly, max_lx, max_ly;
    f32 avg_vz;
};

struct PrimDraw {
    const RecordedPrim& prim;
    PrimBounds bounds;
    u32 layer;
    u8 abr;
    bool ui_bucket;
    bool is_actor;
    bool is_additive_effect;
    bool expand_wide_fade;
    f32 fallback_depth;
    sdk::ScissorRect scissor;
    sdk::DrawMeta meta;
};

struct TexturePass {
    u64 tex_id;
    u8 blend = sdk::kBlendAlpha;
    bool semi_flag = false;
    u8 abr_mode = 0u;
    f32 alpha = 1.0f;
};

[[nodiscard]] sdk::ScissorRect ResolvePrimScissor(const RecordedPrim& prim, const PageProjection& view) noexcept {
    const bool full_page_clip =
        prim.clip_x0 <= 0 && prim.clip_x1 >= view.base_w - 1 && prim.clip_y0 <= 0 && prim.clip_y1 >= view.base_h - 1;
    if ((prim.viewport_clip || view.force_4x3) && full_page_clip) {
        if (view.wide_viewport) {
            const i32 sx0 =
                static_cast<i32>(std::floor((view.wide_margin / view.vis_w) * static_cast<f32>(view.scissor_w)));
            const i32 sx1 = static_cast<i32>(
                std::ceil(((view.base_wf + view.wide_margin) / view.vis_w) * static_cast<f32>(view.scissor_w)));
            return {
                std::clamp<i32>(sx0, 0, static_cast<i32>(view.scissor_w)),
                0,
                std::max<i32>(0, std::min<i32>(sx1, static_cast<i32>(view.scissor_w)) - sx0),
                static_cast<i32>(view.vh),
                true,
            };
        }
        return {0, 0, static_cast<i32>(view.scissor_w), static_cast<i32>(view.vh), true};
    }
    if (full_page_clip) return {};
    const bool full_width =
        view.widescreen_active && !prim.viewport_clip && prim.clip_x0 <= 0 && prim.clip_x1 >= view.base_w - 1;
    const f32 nx0 =
        full_width ? 0.0f : std::clamp((static_cast<f32>(prim.clip_x0) + view.wide_margin) / view.vis_w, 0.0f, 1.0f);
    const f32 ny0 = std::clamp(static_cast<f32>(prim.clip_y0) / view.base_hf, 0.0f, 1.0f);
    const f32 nx1 = full_width
                        ? 1.0f
                        : std::clamp((static_cast<f32>(prim.clip_x1 + 1) + view.wide_margin) / view.vis_w, 0.0f, 1.0f);
    const f32 ny1 = std::clamp(static_cast<f32>(prim.clip_y1 + 1) / view.base_hf, 0.0f, 1.0f);
    const i32 px0 = static_cast<i32>(std::floor(nx0 * static_cast<f32>(view.scissor_w)));
    const i32 py0 = static_cast<i32>(std::floor(ny0 * static_cast<f32>(view.vh)));
    const i32 px1 = static_cast<i32>(std::ceil(nx1 * static_cast<f32>(view.scissor_w)));
    const i32 py1 = static_cast<i32>(std::ceil(ny1 * static_cast<f32>(view.vh)));
    return {px0, py0, std::max<i32>(0, px1 - px0), std::max<i32>(0, py1 - py0), true};
}

[[nodiscard]] bool IsEffect(const RecordedPrim& prim, u8 abr) noexcept {
    return prim.bucket == psx::DrawBucket::Effect || prim.bucket == psx::DrawBucket::EffectFront ||
           (prim.semi && (abr == 1u || abr == 2u));
}

[[nodiscard]] bool IsFieldWater(const RecordedPrim& prim, const DisplayPageBuffer& page) noexcept {
    if (!page.has_field_env || prim.bucket != psx::DrawBucket::FieldScene || !prim.textured ||
        prim.vertex_count != kQuadVertices || (prim.owner_raised && !prim.semi))
        return false;
    const auto& uv = page.vertices[prim.first_vertex];
    return visuals::FieldWater(page.field_env.area_id, prim.tpage, prim.clut, prim.semi, uv.u, uv.v);
}

[[nodiscard]] sdk::DrawMeta BuildPrimDrawMeta(const PrimDraw& draw, const PageProjection& view,
                                              const DisplayPageBuffer& page) noexcept {
    const auto& prim = draw.prim;
    const auto& bounds = draw.bounds;
    sdk::DrawMeta meta{};
    meta.struct_size = static_cast<u32>(sizeof(sdk::DrawMeta));
    const u64 fallback_id = ::core::Fnv1a64MixU64(
        ::core::Fnv1a64MixU64(::core::Fnv1a64MixU64(static_cast<u64>(draw.layer), static_cast<u64>(prim.bucket)),
                              (static_cast<u64>(prim.tpage) << 16u) | static_cast<u64>(prim.clut)),
        static_cast<u64>(prim.owner_raised ? 1u : 0u));
    meta.draw_id =
        kDynamicMeshDrawIdTag | ((prim.owner_name != 0u ? prim.owner_name : fallback_id) & kDrawIdPayloadMask);
    meta.reserved = static_cast<u16>(prim.battle_role & contract::kDrawSideMask);
    meta.support_y = prim.support_y;

    if (draw.ui_bucket) {
        meta.render_class = static_cast<u8>(sdk::RenderClass::UI);
        meta.flags = sdk::kDrawMetaFlagNoBloom;
    } else if (IsEffect(prim, draw.abr)) {
        meta.render_class = static_cast<u8>(sdk::RenderClass::Effect);
        meta.flags = draw.is_additive_effect ? sdk::kDrawMetaFlagNone : sdk::kDrawMetaFlagNoBloom;
    } else if (draw.is_actor) {
        meta.render_class = static_cast<u8>(sdk::RenderClass::Actor);
        meta.flags = sdk::kDrawMetaFlagGrounded | sdk::kDrawMetaFlagNoBloom;
    } else if (IsFieldWater(prim, page)) {
        // River overlays arrive as raised field quads even when their scroll step is zero.
        meta.render_class = static_cast<u8>(sdk::RenderClass::Water);
        meta.flags = sdk::kDrawMetaFlagNoBloom;
    } else if (prim.owner_raised) {
        meta.render_class = static_cast<u8>(sdk::RenderClass::RaisedProp);
        meta.flags = sdk::kDrawMetaFlagOccluder | sdk::kDrawMetaFlagNoBloom;
        if (!(bounds.avg_vz > 0.0f)) meta.flags |= contract::kDrawMetaFlagPainterDepth;
    } else {
        meta.render_class = static_cast<u8>(sdk::RenderClass::Terrain);
        meta.flags = sdk::kDrawMetaFlagNoBloom;
    }
    if (view.widescreen_active && !draw.ui_bucket && (bounds.min_lx < 0.0f || bounds.max_lx > view.base_wf)) {
        meta.flags = static_cast<u8>(meta.flags | contract::kDrawMetaFlagWidescreenStaged);
    }
    return meta;
}

[[nodiscard]] PrimBounds MeasurePrimitive(const RecordedPrim& prim, const DisplayPageBuffer& page) noexcept {
    f32 min_lx = page.vertices[prim.first_vertex].x;
    f32 max_lx = min_lx;
    f32 min_ly = page.vertices[prim.first_vertex].y;
    f32 max_ly = min_ly;
    f32 avg_vz = page.vertices[prim.first_vertex].view_z;
    for (u8 i = 1u; i < prim.vertex_count; ++i) {
        const auto& v = page.vertices[static_cast<usize>(prim.first_vertex) + i];
        min_lx = std::min(min_lx, v.x);
        max_lx = std::max(max_lx, v.x);
        min_ly = std::min(min_ly, v.y);
        max_ly = std::max(max_ly, v.y);
        avg_vz += v.view_z;
    }
    avg_vz /= static_cast<f32>(prim.vertex_count);

    return {min_lx, min_ly, max_lx, max_ly, avg_vz};
}

[[nodiscard]] bool CoversWideViewport(const RecordedPrim& prim, const PrimBounds& bounds,
                                      const PageProjection& view) noexcept {
    return view.widescreen_active && !prim.textured && !prim.viewport_clip &&
           (prim.bucket == psx::DrawBucket::TopFade || prim.bucket == psx::DrawBucket::Backdrop ||
            prim.bucket == psx::DrawBucket::EffectFront || prim.bucket == psx::DrawBucket::Effect) &&
           bounds.min_lx <= 1.0f && bounds.max_lx >= view.base_wf - 1.0f && bounds.min_ly <= 1.0f &&
           bounds.max_ly >= view.base_hf - 1.0f;
}

[[nodiscard]] bool IsNativeUI(const RecordedPrim& prim) noexcept {
    return prim.bucket == psx::DrawBucket::GameUI || (prim.bucket == psx::DrawBucket::TopFade && prim.textured) ||
           (prim.bucket == psx::DrawBucket::Unknown && prim.scene_layer == psx::SceneLayer::Overlay);
}
void AppendWeatherMotion(const sdk::HostServiceTable& services, const sdk::SceneEnvironment& env,
                         const FieldEnvironment& fe, f32 vis_w, f32 base_h, std::vector<sdk::VfxCue>& cues) {
    // Older hosts dispatch unknown cue kinds as bursts. Only opt-in renderers receive weather motion.
    if (!sdk::SupportsVfxCues(&services) || (services.capability_flags & sdk::kServiceCapWeatherMotion) == 0u) return;
    if (env.weather_intensity <= 0.0f || env.interior) return;
    // Field scripts can pan through visible dust while player input and the clock are locked.
    if ((fe.flags & SceneEnvFlagPaused) != 0u && !HasScriptedFieldCamera(fe.area_id)) return;
    if (!std::isfinite(fe.cam_x) || !std::isfinite(fe.cam_y) || !std::isfinite(fe.cam_yaw)) return;
    auto& motion = cues.emplace_back();
    motion.kind = ENGINE_VFX_CUE_KIND_WEATHER_MOTION;
    motion.x = fe.cam_x;
    motion.y = fe.cam_y;
    motion.z = fe.cam_yaw;
    motion.target_x = vis_w;
    motion.target_y = base_h;
}

struct SpellEmitContext {
    const visuals::Presentation& presentation;
    const DisplayPageBuffer& page;
    const FieldEnvironment& fe;
    const PageProjection& view;
    std::span<const sdk::MeshDraw> meshes;
    std::span<const sdk::DrawMeta> meta;
    f32 vwf;
    f32 vhf;
    u64 frame_counter = 0u;
};

struct SpellAnchors {
    sdk::Float3 head;
    sdk::Float3 target;
    sdk::Float3 caster;
    bool live;
};

[[nodiscard]] bool CoversAnchor(const sdk::MeshDraw& mesh, i32 x, i32 y) noexcept {
    const auto& clip = mesh.scissor;
    return mesh.depth_write &&
           (!clip.enabled || (x >= clip.x && y >= clip.y && x < clip.x + clip.w && y < clip.y + clip.h));
}

// Screen-only emitters use the painted floor. A target with a depth keeps it if its
// light can reach any opaque receiver along the ray, including the target itself.
// Only terrain can supply a replacement depth, never a foreground sprite panel.
[[nodiscard]] f32 FloorDepth(const PageProjection& view, std::span<const sdk::MeshDraw> meshes,
                             std::span<const sdk::DrawMeta> meta, sdk::Float3 anchor,
                             f32 target_radius_vh = 0.0f) noexcept {
    const auto vec = [](sdk::Float3 p) { return Vec3{p.x, p.y, p.z}; };
    const Vec3 eye = vec(view.cam_basis.eye);
    const auto point = UnprojectScreenToWorld(anchor.x, anchor.y, 0.5f, view.focals, view.cam_basis);
    const Ray ray{eye, (vec(point) - eye) / CameraDepth(0.5f)};
    const i32 x = static_cast<i32>(anchor.x * static_cast<f32>(view.scissor_w));
    const i32 y = static_cast<i32>(anchor.y * static_cast<f32>(view.vh));
    const f32 reach = target_radius_vh * anchor.z / view.focals.half_focal_y;
    f32 nearest = kCameraFar;
    f32 result = anchor.z;
    for (usize i = meshes.size(); i > 0u; --i) {
        const auto& mesh = meshes[i - 1u];
        const bool terrain = meta[i - 1u].render_class == static_cast<u8>(sdk::RenderClass::Terrain);
        if ((!terrain && reach == 0.0f) || !CoversAnchor(mesh, x, y)) continue;
        const auto vertex = [&](usize j) { return vec(mesh.vertices[mesh.indices[j]].position); };
        for (usize j = mesh.index_count; j >= kTriangleVertices; j -= kTriangleVertices) {
            const Triangle3D tri{vertex(j - 3u), vertex(j - 2u), vertex(j - 1u)};
            const auto depth = IntersectRayTriangle(ray, tri);
            if (!depth || *depth < kCameraNear) continue;
            if (reach == 0.0f) return *depth;
            const f32 gap = std::abs(*depth - anchor.z);
            if (gap <= reach) return anchor.z;
            if (terrain && gap < nearest) {
                nearest = gap;
                result = *depth;
            }
        }
    }
    return result;
}

// Project both the cue and its light onto the same depth planes as the mesh vertices.
[[nodiscard]] SpellAnchors ResolveSpellAnchors(const SpellEmitContext& sctx, f32 radius_vh) noexcept {
    const FieldEnvironment& fe = sctx.fe;
    const bool has_target = (fe.battle_visual_flags & SceneBattleVisTargetActor) != 0u;
    const f32 caster_lx = static_cast<f32>(fe.active_actor_x);
    const f32 caster_ly = static_cast<f32>(fe.active_actor_y);
    const f32 target_lx = has_target ? static_cast<f32>(fe.target_actor_x) : caster_lx;
    const f32 target_ly = has_target ? static_cast<f32>(fe.target_actor_y) : caster_ly;
    const LiveEffectCentroid live_fx = MeasureLiveBattleEffectCentroid(
        sctx.page, -sctx.view.wide_margin, sctx.view.vis_w - sctx.view.wide_margin, 0.0f, sctx.view.base_hf);
    const f32 head_lx = live_fx.valid ? live_fx.x : target_lx;
    const f32 head_ly = live_fx.valid ? live_fx.y : target_ly;
    const auto project = [&](f32 x, f32 y, f32 depth) -> sdk::Float3 {
        return {std::clamp((x + sctx.view.wide_margin) / sctx.view.vis_w, 0.0f, 1.0f),
                std::clamp(y / sctx.view.base_hf, 0.0f, 1.0f), CameraDepth(depth)};
    };
    const f32 target_z = has_target && fe.target_actor_view_z > 0.0f ? fe.target_actor_view_z : fe.active_actor_view_z;
    const f32 target_depth = MapViewZToDepthNdc(target_z, 0.5f);
    const f32 head_depth = live_fx.valid ? MapViewZToDepthNdc(live_fx.view_z, target_depth) : target_depth;
    auto head = project(head_lx, head_ly, head_depth);
    if (live_fx.view_z <= 0.0f) {
        const bool targeting = !live_fx.valid && has_target && fe.target_actor_view_z > 0.0f;
        head.z = FloorDepth(sctx.view, sctx.meshes, sctx.meta, head, targeting ? radius_vh : 0.0f);
    }
    return {head, project(target_lx, target_ly, target_depth),
            project(caster_lx, caster_ly, MapViewZToDepthNdc(fe.active_actor_view_z, target_depth)), live_fx.valid};
}

void EmitSpellLights(const SpellEmitContext& sctx, const SpellAnchors& anchors, const SpellVisualRecipe& recipe,
                     std::vector<sdk::LocalLight>& lights) {
    const auto emit = [&](sdk::Float3 pos, f32 radius, sdk::ColorRGBA color, f32 intensity, bool shadow) {
        const u32 flags = sdk::kLightFlagViewDepth | (shadow ? sdk::kLightFlagCastsShadow : 0u);
        lights.push_back({pos.x * sctx.vwf, pos.y * sctx.vhf, pos.z, radius * sctx.vhf, color.r, color.g, color.b,
                          intensity, sdk::kLightPrioritySecondaryAccent, flags});
    };
    emit(anchors.head, recipe.radius_vh, recipe.color, recipe.intensity, recipe.casts_shadow);
    if (!anchors.live) return;
    if (recipe.action == AuraAction::Beam && (sctx.fe.battle_visual_flags & SceneBattleVisTargetActor) != 0u) {
        const f32 radius = recipe.radius_vh * 0.85f;
        auto target = anchors.target;
        target.z = FloorDepth(sctx.view, sctx.meshes, sctx.meta, target, radius);
        constexpr f32 kBeamTargetStrength = 0.78f;
        emit(target, radius, recipe.color, recipe.intensity * kBeamTargetStrength, recipe.casts_shadow);
    } else if (sctx.fe.active_ability_id == kKyrie) {
        constexpr sdk::ColorRGBA kKyrieLight{0.58f, 0.86f, 1.0f, 1.0f};
        constexpr f32 kKyrieReach = 1.25f;
        constexpr f32 kKyrieStrength = 0.34f;
        emit(anchors.head, recipe.radius_vh * kKyrieReach, kKyrieLight, recipe.intensity * kKyrieStrength, false);
    }
}

[[nodiscard]] SpellVisualRecipe ResolveSpellVisualRecipe(const SpellEmitContext& sctx) noexcept {
    const auto& fe = sctx.fe;
    if (fe.active_ability_id > 0u && fe.active_ability_id < kRetailAbilityCount)
        return sctx.presentation.Spell(fe.active_ability_id);
    constexpr f32 kFocusedRadius = 0.24f;
    constexpr f32 kWideRadius = 0.28f;
    constexpr f32 kFallbackIntensity = 0.92f;
    const bool focused = fe.active_element_mask == 0u || (fe.active_element_mask & (0x04u | 0x20u)) != 0u;
    return {.color = ElementLightColor(fe.active_element_mask),
            .radius_vh = focused ? kFocusedRadius : kWideRadius,
            .intensity = kFallbackIntensity,
            .casts_shadow = true};
}

void EmitActiveSpellEffects(const SpellEmitContext& sctx, std::vector<sdk::LocalLight>& out_lights,
                            std::vector<sdk::VfxCue>& out_cues, u64& last_cue_frame, u16& last_cue_ability) {
    const FieldEnvironment& fe = sctx.fe;
    const SpellVisualRecipe recipe = ResolveSpellVisualRecipe(sctx);
    if (recipe.motif_id == kReservedSpellMotif && recipe.intensity <= 0.0f) return;
    const SpellAnchors anchors = ResolveSpellAnchors(sctx, recipe.radius_vh);
    if (recipe.EmitsLight()) EmitSpellLights(sctx, anchors, recipe, out_lights);

    constexpr u64 kSpellCueCadenceFrames = 4u;
    const bool new_cast = (fe.active_ability_id != last_cue_ability) || (sctx.frame_counter < last_cue_frame) ||
                          ((sctx.frame_counter - last_cue_frame) >= kSpellCueCadenceFrames);
    if (recipe.motif_id == kReservedSpellMotif || !new_cast) return;
    last_cue_ability = fe.active_ability_id;
    last_cue_frame = sctx.frame_counter;
    out_cues.push_back(visuals::MakeSpellCue(recipe, anchors.head, anchors.caster));
}

[[nodiscard]] f32 ResolveBridgeCameraPitch(const EnhancementPolicy& policy, const DisplayPageBuffer& page) noexcept {
    const bool use_pitch = policy.hd_lighting && !policy.IsVanilla() && page.has_field_env &&
                           page.field_env.region != SceneDefault && page.field_env.region != SceneWater &&
                           (page.field_env.flags & SceneEnvFlagPaused) == 0u;
    return use_pitch ? CurrentFieldCameraPitchRad() : 0.0f;
}

template <class DepthMap>
void RecordSupportDepth(DepthMap& support_view_z, const RecordedPrim& p, f32 prim_vz, bool hd_lighting) {
    const u64 shadow_owner = ShadowOwner(p);
    if (!hd_lighting || !(prim_vz > 0.0f) || shadow_owner == 0u || p.semi) return;
    if (!p.owner_anchored && !p.owner_sprite && p.battle_role == 0u) return;
    if (p.bucket == psx::DrawBucket::Effect || p.bucket == psx::DrawBucket::EffectFront) return;
    auto [sit, sinserted] = support_view_z.try_emplace(shadow_owner, prim_vz);
    if (!sinserted) sit->second = std::max(sit->second, prim_vz);
}

[[nodiscard]] PageProjection ProjectPage(const EmitFrameContext& ctx, const EnhancementPolicy& eff_policy, u32 vw,
                                         u32 vh) {
    const auto& page = ctx.page;
    const i32 base_w = ctx.gpu.disp_w > 0 ? ctx.gpu.disp_w : psx::kRetailViewportWidth;
    const i32 base_h = ctx.gpu.disp_h > 0 ? ctx.gpu.disp_h : psx::GPURegisters::kDefaultHeight;
    const f32 base_wf = static_cast<f32>(base_w);
    const f32 base_hf = static_cast<f32>(base_h);
    const bool force_4x3 =
        !eff_policy.widescreen || (page.has_field_env && (page.field_env.flags & SceneEnvFlagStandard4x3Scene) != 0u);
    const f32 host_aspect = static_cast<f32>(vw) / static_cast<f32>(vh);
    const bool wide_viewport = eff_policy.widescreen && host_aspect > (kStandard4x3Aspect * kWidescreenDeadzone);
    const bool widescreen_active = !force_4x3 && wide_viewport;
    const f32 effective_aspect = wide_viewport ? host_aspect : kStandard4x3Aspect;
    const f32 vis_w = wide_viewport ? (base_hf * effective_aspect) : base_wf;
    const f32 wide_margin = wide_viewport ? (0.5f * (vis_w - base_wf)) : 0.0f;
    const u32 scissor_w =
        wide_viewport
            ? vw
            : std::min<u32>(
                  vw, std::max<u32>(1u, static_cast<u32>(std::lround(static_cast<f32>(vh) * kStandard4x3Aspect))));

    const f32 pitch = ResolveBridgeCameraPitch(eff_policy, page);
    return {.base_w = base_w,
            .base_h = base_h,
            .base_wf = base_wf,
            .base_hf = base_hf,
            .scissor_w = scissor_w,
            .vh = vh,
            .wide_viewport = wide_viewport,
            .widescreen_active = widescreen_active,
            .force_4x3 = force_4x3,
            .wide_margin = wide_margin,
            .vis_w = vis_w,
            .focals = ComputeCameraHalfFocals(kCameraFocal, effective_aspect),
            .cam_basis = BuildBridgeCameraBasis(pitch),
            .pitch = pitch,
            .vw = vw};
}

} // namespace

AuraAction ResolveAuraAction(u16 ability_id) noexcept {
    constexpr u16 kEnemyKyrie = 207u;
    constexpr u16 kRestoreForm = 217u;
    if (ability_id == kKyrie || ability_id == kEnemyKyrie) return AuraAction::Kyrie;
    if (ability_id == kRestoreForm) return AuraAction::Restore;
    if (ability_id >= kRetailAbilityCount) return AuraAction::None;
    const auto& recipe = kSpellVisualRecipes[ability_id];
    return recipe.motif_id == kReservedSpellMotif ? AuraAction::None : recipe.action;
}

SceneEmitter::SceneEmitter() {
    constexpr usize kOwnerCount = 64u;
    constexpr usize kQuads = 8192u;
    constexpr usize kBatches = 1024u;
    constexpr usize kAuxiliaryItems = 16u;
    m_owner_view_z.reserve(kOwnerCount);
    m_support_view_z.reserve(kOwnerCount);
    m_flush_vertices.reserve(kQuads * kQuadVertices);
    m_flush_indices.reserve(kQuads * ::core::kQuadTriangleIndexCount);
    m_flush_slices.reserve(kBatches);
    m_flush_meshes.reserve(kBatches);
    m_flush_meta.reserve(kBatches);
    m_flush_sprites.reserve(kAuxiliaryItems);
    m_flush_lights.reserve(kAuxiliaryItems);
    m_flush_casters.reserve(kAuxiliaryItems);
    m_flush_cues.reserve(kAuxiliaryItems);
}

void SceneEmitter::PushVisualDiagBindings(const sdk::HostServiceTable& services,
                                          const EnhancementPolicy& policy) noexcept {
    const auto ui = contract::HostServices{&services}.UI();
    if (!m_diag_dirty || !policy.rmlui_overlay || !ui.Available() || services.ui->set_value == nullptr) {
        return;
    }
    const auto set_b = [&](const char* k, bool v) noexcept {
        const sdk::UIValue val{contract::kUIBool, v, 0, 0.0, nullptr};
        (void)ui.SetValue(k, val);
    };
    const auto set_i = [&](const char* k, i64 v) noexcept {
        const sdk::UIValue val{contract::kUIInt, false, v, 0.0, nullptr};
        (void)ui.SetValue(k, val);
    };
    constexpr u8 kLastRevealMode = 7u;
    constexpr f32 kPercentScale = 100.0f;
    set_i("video.occlusion_reveal", static_cast<i64>(std::min<u8>(m_diag.occlusion_mode, kLastRevealMode)));
    set_i("video.occlusion_reveal_strength",
          static_cast<i64>(std::lround(std::clamp(m_diag.occlusion_strength, 0.0f, 1.0f) * kPercentScale)));
    set_i("video.occlusion_reveal_softness",
          static_cast<i64>(std::lround(std::clamp(m_diag.occlusion_softness, 0.0f, 1.0f) * kPercentScale)));
    set_b("video.modern_shadows", m_diag.shadows_enabled);
    set_b("video.modern_lighting", m_diag.lighting_enabled);
    m_diag_dirty = false;
}

void SceneEmitter::SubmitAuraPage(const sdk::HostServiceTable& services, const DisplayPageBuffer& page, f32 wide_margin,
                                  f32 vis_w, f32 base_h) {
    constexpr u32 kOwnerShift = 32u;
    const bool tailored = sdk::SupportsAuras(&services);
    std::array<sdk::AuraSample, kSceneMaxBattleCombatants> samples;
    usize count = 0u;
    const usize first = m_flush_cues.size();
    for (const auto& a : std::span{page.aura_anchors}.first(page.aura_count)) {
        if (!tailored && a.kind == 0u) continue;
        const auto it = std::ranges::find_if(m_support_rows, [&](const auto& pair) {
            return ((pair.first >> kOwnerShift) & kAuraOwnerKeyMask28) == a.owner_key;
        });
        if (it == m_support_rows.end()) continue;
        const auto& support = it->second;
        const f32 row = std::max(static_cast<f32>(a.screen_y), support.row);
        const f32 height = std::clamp(row - support.top, 6.0f, 120.0f);
        if (tailored) {
            if (!ProjectAuraPose(samples[count], a.pose, height, support.clearance)) continue;
            ++count;
        }
        m_flush_cues.push_back(sdk::VfxCue{
            .kind = kVfxCueKindStatusAura,
            .motif_id = a.owner_key,
            .x = std::clamp((static_cast<f32>(a.screen_x) + wide_margin) / vis_w, 0.0f, 1.0f),
            .y = std::clamp((row + support.clearance) / base_h, 0.0f, 1.0f),
            .z = std::max(0.0f, a.view_z),
            .target_x = DeriveStableAuraPhase(a.stable_identity),
            .target_y = height,
            .target_z = support.clearance,
            .intensity = tailored ? 1.0f : a.intensity,
            .scale = a.secondary_strength,
            .flags = PackStatusAuraFlags(a.rgb24, a.kind, a.is_enemy != 0u),
        });
    }
    if (tailored && !sdk::SubmitAuras(&services, std::span{samples}.first(count))) m_flush_cues.resize(first);
}

namespace {
void ApplySunlight(sdk::SceneEnvironment& env, const FieldEnvironment& fe, const BiomeLightingProfile& biome) {
    env.interior = biome.interior;
    if ((fe.flags & SceneEnvFlagHasClock) != 0u) {
        constexpr f32 kHoursPerDay = 24.0f;
        constexpr f32 kSecondsPerDay = 86400.0f;
        env.time_of_day = std::fmod(static_cast<f32>(fe.clock_tick) * kHoursPerDay / kSecondsPerDay, kHoursPerDay);
    }
    const f32 sun_yaw = std::isfinite(fe.cam_yaw) ? fe.cam_yaw : 0.6f;
    constexpr f32 kSunHorizontal = 0.48f;
    constexpr f32 kBattleSunDepth = 0.42f;
    const f32 raw_sun_z = std::sin(sun_yaw) * kSunHorizontal;
    const f32 sun_z =
        biome.sun_min_z > 0.0f ? std::max(biome.sun_min_z, std::abs(std::sin(sun_yaw)) * kBattleSunDepth) : raw_sun_z;
    env.sun_direction = {std::cos(sun_yaw) * kSunHorizontal, biome.sun_elevation, sun_z};

    env.ambient_color = biome.ambient;
    env.sun_color = biome.sun;
}

void ApplyWeather(sdk::SceneEnvironment& env, const FieldEnvironment& fe, const BiomeLightingProfile& biome,
                  WindMode wind, u8 phase_override) {
    const bool auto_fishing =
        (fe.region == SceneWater && fe.area_id == 0u && fe.light_atlas == SceneAtlasCommon && fe.combatant_count == 0u);
    const bool paused_menu = (fe.flags & SceneEnvFlagPaused) != 0u;

    env.presentation_phase = static_cast<u8>(auto_fishing ? sdk::PresentationPhase::Fishing : biome.phase);
    if (biome.weather_kind != 0u) {
        env.weather_kind = biome.weather_kind;
        env.weather_intensity = (wind == WindMode::Off) ? 0.0f : biome.weather_intensity;
    }
    if (paused_menu) env.presentation_phase = static_cast<u8>(sdk::PresentationPhase::Menu);
    if (phase_override != SceneEmitter::kAutoPresentationPhase) env.presentation_phase = phase_override;

    const bool is_fishing = env.presentation_phase == static_cast<u8>(sdk::PresentationPhase::Fishing);
    if (!env.interior && !paused_menu && !is_fishing && env.weather_kind == 0u) {
        constexpr f32 kWindIntensity = 0.24f;
        env.weather_intensity = wind == WindMode::On ? kWindIntensity : 0.0f;
        if (wind == WindMode::Reduced) env.weather_intensity = kWindIntensity * 0.5f;
    }
}
} // namespace
void SceneEmitter::SubmitEnvironmentAndAux(const sdk::HostServiceTable& services, const EmitFrameContext& ctx,
                                           const EnhancementPolicy& policy, const PageProjection& view) {
    const auto& page = ctx.page;
    const auto& fe = page.has_field_env ? page.field_env : ctx.last_field_env;
    const f32 vwf = static_cast<f32>(view.vw);
    const f32 vhf = static_cast<f32>(view.vh);
    sdk::SceneEnvironment env = MakeNeutralEnv(page.clear_color);
    constexpr sdk::Float3 kDefaultSunDirection{0.35f, 0.85f, 0.40f};
    constexpr sdk::ColorRGBA kDefaultSunColor{1.0f, 0.96f, 0.88f, 1.0f};
    constexpr f32 kNoon = 12.0f;
    env.sun_direction = kDefaultSunDirection;
    env.sun_color = kDefaultSunColor;
    env.time_of_day = kNoon;
    env.widescreen_mode = (policy.widescreen && view.widescreen_active) ? 1u : 0u;
    env.warp_epoch = ctx.warp_epoch;

    m_flush_casters.clear();
    m_flush_cues.clear();
    PushVisualDiagBindings(services, policy);

    const bool enhanced = policy.hd_lighting && !policy.IsVanilla() && page.has_field_env;
    if (enhanced && (fe.region != SceneDefault || fe.light_atlas != SceneAtlasCommon)) {
        env.hd_lighting = m_diag.lighting_enabled;
        env.tonemap = sdk::kTonemapPbrNeutral;
        const bool spell_active = (fe.battle_visual_flags & SceneBattleVisSpellActive) != 0u;
        const BiomeLightingProfile biome = ResolveBiomeLightingProfile(fe);

        ApplySunlight(env, fe, biome);
        m_presentation.ApplyLighting(fe.area_id, env);
        ApplyWeather(env, fe, biome, m_diag.wind_mode, m_phase_override);
        const bool is_fishing = env.presentation_phase == static_cast<u8>(sdk::PresentationPhase::Fishing);
        if (m_diag.lighting_enabled && !is_fishing && spell_active && (fe.flags & SceneEnvFlagNoEffectLight) == 0u) {
            const SpellEmitContext sctx{m_presentation,   page, fe, view, m_flush_meshes, m_flush_meta, vwf, vhf,
                                        ctx.frame_counter};
            EmitActiveSpellEffects(sctx, m_flush_lights, m_flush_cues, m_last_spell_cue_frame,
                                   m_last_spell_cue_ability);
        }
    }

    if (services.render->set_environment != nullptr) (void)services.render->set_environment(services.host, &env);
    (void)sdk::SubmitLocalLights(&services, m_flush_lights);
    (void)sdk::SubmitShadowCasters(&services, m_flush_casters);
    const bool emit_auras = enhanced && m_diag.lighting_enabled && fe.region != SceneDefault &&
                            fe.region != SceneWater && (fe.flags & SceneEnvFlagPaused) == 0u;
    if (emit_auras && page.aura_count != 0u) {
        SubmitAuraPage(services, page, view.wide_margin, view.vis_w, view.base_hf);
    }
    AppendWeatherMotion(services, env, fe, view.vis_w, view.base_hf, m_flush_cues);
    (void)sdk::SubmitVfxCues(&services, m_flush_cues);
}

void SceneEmitter::Support::AddPanel(const DisplayPageBuffer& page, const RecordedPrim& p) {
    const auto vertices = std::span{page.vertices}.subspan(p.first_vertex, p.vertex_count);
    for (const auto& v : vertices) row = std::max(row, v.y);
    if (faces++ == 0u) {
        for (const auto& v : vertices) common[common_count++] = {v.x, v.y};
    } else {
        for (u8 i = common_count; i > 0u; --i) {
            auto& point = common[i - 1u];
            if (std::ranges::none_of(vertices, [&](const auto& v) { return point.x == v.x && point.y == v.y; })) {
                point = common[--common_count];
            }
        }
    }
}

void SceneEmitter::GatherSupport(const VramTextureCache& vram, const DisplayPageBuffer& page, const RecordedPrim& p) {
    const u32 blend = (static_cast<u32>(p.tpage) >> 5u) & 3u;
    // A mixed palette still contains opaque body texels during a fade.
    if ((p.owner_anchored || p.owner_raised) && ShadowOwner(p) != 0u && (!p.semi || (p.textured && blend == 0u)) &&
        p.bucket != psx::DrawBucket::Effect && p.bucket != psx::DrawBucket::EffectFront) {
        auto& support = m_support_rows[ShadowOwner(p)];
        support.origin = std::max(support.origin, p.anchor_row);
        if (page.aura_count != 0u) {
            support.clearance = std::max(support.clearance, p.clearance);
            for (const auto& vertex : std::span{page.vertices}.subspan(p.first_vertex, p.vertex_count)) {
                support.top = std::min(support.top, vertex.y);
            }
        }
        if (p.owner_raised) {
            support.AddPanel(page, p);
        } else {
            ExtendSupport(vram, page, p, support.row);
        }
    }
}

void SceneEmitter::SmoothSupports(u64 tick) {
    // Filter pose-dependent trim only. Camera movement and the ground anchor stay responsive.
    constexpr f32 kPoseCutRows = 12.0f;
    constexpr f32 kTrimTauFrames = 3.0f;
    for (auto& [id, support] : m_support_rows) {
        if (support.faces > 2u && support.common_count == 2u) {
            const auto& a = support.common[0];
            const auto& b = support.common[1];
            if (std::abs(a.y - b.y) > std::abs(a.x - b.x)) support.row = std::max(a.y, b.y);
        }
        if (support.row == std::numeric_limits<f32>::lowest()) support.row = support.origin;
        support.tick = tick;
        support.offset = support.row - support.origin;
        if (const auto prev = m_last_support.find(id); prev != m_last_support.end() &&
                                                       support.tick >= prev->second.tick && support.origin != 0.0f &&
                                                       std::abs(support.offset - prev->second.offset) < kPoseCutRows) {
            const auto dt = static_cast<f32>(support.tick - prev->second.tick);
            const f32 smoothed = std::lerp(prev->second.offset, support.offset, 1.0f - std::exp(-dt / kTrimTauFrames));
            // A filtered contact cannot trail below the current boot as the pose lifts.
            support.offset = support.faces == 0u ? std::min(smoothed, support.offset) : smoothed;
            support.row = support.origin + support.offset;
        }
    }
}

void SceneEmitter::BuildOwnerSupports(const VramTextureCache& vram, const EmitFrameContext& ctx, bool hd_lighting) {
    const auto& page = ctx.page;
    m_owner_view_z.clear();
    m_support_view_z.clear();
    constexpr u8 kMaxFaceCorners = 4u;
    m_last_support.swap(m_support_rows);
    m_support_rows.clear();
    if (m_support_epoch != ctx.warp_epoch) {
        m_last_support.clear();
        m_support_epoch = ctx.warp_epoch;
    }
    for (const auto& p : page.prims) {
        if (p.owner_name == 0u || p.vertex_count == 0u || p.vertex_count > kMaxFaceCorners ||
            static_cast<usize>(p.first_vertex) + p.vertex_count > page.vertices.size()) {
            continue;
        }
        if (hd_lighting) GatherSupport(vram, page, p);
        f32 prim_vz = 0.0f;
        for (u8 i = 0u; i < p.vertex_count; ++i) {
            const f32 vz = page.vertices[static_cast<usize>(p.first_vertex) + i].view_z;
            if (vz > 0.0f && std::isfinite(vz)) {
                prim_vz = vz;
                auto [it, inserted] = m_owner_view_z.try_emplace(p.owner_name, vz);
                if (!inserted) it->second = std::min(it->second, vz);
                break;
            }
        }
        RecordSupportDepth(m_support_view_z, p, prim_vz, hd_lighting);
    }
    SmoothSupports(ctx.frame_counter);
}

void SceneEmitter::SetShadowMeta(sdk::DrawMeta& meta, const RecordedPrim& prim, f32 base_hf) const {
    // Every cell of an actor shares one projected origin, including mirrored and scaled cells.
    if (const auto it = m_support_rows.find(ShadowOwner(prim));
        it != m_support_rows.end() && (meta.render_class == static_cast<u8>(sdk::RenderClass::Actor) ||
                                       meta.render_class == static_cast<u8>(sdk::RenderClass::RaisedProp))) {
        meta.flags |= contract::kDrawMetaFlagScreenSupport;
        meta.draw_id = kDynamicMeshDrawIdTag | (ShadowOwner(prim) & kDrawIdPayloadMask);
        meta.support_y = (it->second.row + prim.clearance) / base_hf;
        if (prim.clearance > 1.0f)
            meta.flags &= static_cast<u8>(~sdk::kDrawMetaFlagGrounded);
        else
            meta.flags |= sdk::kDrawMetaFlagGrounded;
    } else if (meta.render_class == static_cast<u8>(sdk::RenderClass::Terrain) &&
               prim.bucket != psx::DrawBucket::Backdrop && !prim.semi && prim.owner_name != 0u) {
        meta.flags |= contract::kDrawMetaFlagShadowReceiver;
    }
}

void SceneEmitter::SubmitLists(const sdk::HostServiceTable& services, sdk::ColorRGBA clear) const {
    if (services.render->draw_meshes != nullptr) {
        (void)services.render->draw_meshes(services.host, m_flush_meshes.empty() ? nullptr : m_flush_meshes.data(),
                                           m_flush_meshes.size());
    }
    if (services.render->draw_sprites != nullptr) {
        (void)services.render->draw_sprites(services.host, m_flush_sprites.empty() ? nullptr : m_flush_sprites.data(),
                                            m_flush_sprites.size());
    }
    if (sdk::SupportsDrawMeta(&services)) {
        (void)services.render->submit_draw_meta(services.host, m_flush_meta.empty() ? nullptr : m_flush_meta.data(),
                                                m_flush_meta.size());
    }
    if (sdk::SupportsPlay(&services) && services.draw_2d != nullptr) {
        const sdk::DrawList2D dl{clear, nullptr, 0u};
        (void)services.draw_2d(services.host, &dl);
    }
}

void SceneEmitter::SubmitMovie(const sdk::HostServiceTable& services, VramTextureCache& vram,
                               const EmitFrameContext& ctx, f32 host_aspect) {
    u64 quad_tex_id = 0u;
    if (ctx.movie_frame.active && services.render->upload_texture) {
        const usize byte_count =
            static_cast<usize>(ctx.movie_frame.width) * static_cast<usize>(ctx.movie_frame.height) * 4u;
        const sdk::TextureUpload tex{kMovieTextureId,
                                     ctx.movie_frame.width,
                                     ctx.movie_frame.height,
                                     ctx.movie_frame.rgba8,
                                     byte_count,
                                     false,
                                     sdk::kTextureFormatRGBA8,
                                     0u};
        if (services.render->upload_texture(services.host, &tex)) quad_tex_id = kMovieTextureId;
    }
    if (quad_tex_id == 0u &&
        vram.UploadDisplayTexture(services, true, ctx.gpu.disp_x, ctx.gpu.disp_y, ctx.gpu.disp_w, ctx.gpu.disp_h)) {
        quad_tex_id = kDisplayVramTextureId;
    }
    const bool allow_wide = ctx.policy.widescreen && !m_diag.vanilla;
    const f32 movie_w =
        (allow_wide && host_aspect > kStandard4x3Aspect) ? std::min(1.0f, kStandard4x3Aspect / host_aspect) : 1.0f;
    const sdk::CameraView cam = MakeScreenCamera(ctx.camera_cut_epoch, allow_wide);
    const sdk::SceneEnvironment movie_env = MakeNeutralEnv();
    if (services.render->set_camera) (void)services.render->set_camera(services.host, &cam);
    if (services.render->set_environment) (void)services.render->set_environment(services.host, &movie_env);
    if (quad_tex_id != 0u) {
        m_flush_sprites.push_back(MakeScreenQuadSprite(0.5f * (1.0f - movie_w), movie_w, quad_tex_id, kLayerGameUi));
    }
    (void)sdk::SubmitLocalLights(&services, {});
    (void)sdk::SubmitShadowCasters(&services, {});
    (void)sdk::SubmitVfxCues(&services, {});
    SubmitLists(services, movie_env.clear_color);
    ctx.last_primitive_count = m_flush_sprites.size();
}

f32 SceneEmitter::OwnerDepth(u64 owner, f32 depth) const {
    if (depth > 0.0f) return depth;
    const auto it = m_owner_view_z.find(owner);
    return it == m_owner_view_z.end() ? 0.0f : it->second;
}

f32 SceneEmitter::SupportDepth(u64 shadow_owner, u64 owner, f32 depth) const {
    if (const auto it = m_support_view_z.find(shadow_owner); it != m_support_view_z.end() && it->second > 0.0f) {
        return it->second;
    }
    return OwnerDepth(owner, depth);
}

namespace {
using visuals::FixtureCell;
using visuals::FixtureMount;
using visuals::Lamp;

std::span<const FixtureCell> FieldFixtures(const DisplayPageBuffer& page, bool enabled) noexcept {
    const auto& env = page.field_env;
    if (!enabled || !page.has_field_env || (env.flags & SceneEnvFlagNoEffectLight) != 0u || env.region == SceneBattle ||
        env.region == SceneOutdoorBattle || env.region == SceneWater || env.region == SceneMap ||
        env.battle_visual_flags != 0u)
        return {};
    const u16 atlas = env.region == SceneCamp ? static_cast<u16>(SceneAtlasCamp) : env.light_atlas;
    return visuals::FixtureCells(atlas);
}

bool BlackVertex(const RecordedVertex& v) noexcept {
    return std::max({v.r, v.g, v.b}) == 0u;
}

bool VisibleTexel(u16 texel, const RecordedPrim& p, const TexturePass& pass) noexcept {
    constexpr u16 kStp = 0x8000u;
    return texel != 0u && (!p.semi || pass.semi_flag == ((texel & kStp) != 0u));
}

bool LitFixtureTexel(Lamp lamp, u16 texel, FixtureMount mount = FixtureMount::Surface) noexcept {
    constexpr u32 kChannel = 31u;
    constexpr u32 kGreenShift = 5u;
    constexpr u32 kBlueShift = 10u;
    constexpr u32 kFlameRed = 24u;
    constexpr u32 kFlameGreen = 10u;
    constexpr u32 kSignalRed = 22u;
    constexpr u32 kCoolPeak = 16u;
    constexpr u32 kSeparation = 4u;
    const u32 color = texel;
    const u32 r = color & kChannel;
    const u32 g = (color >> kGreenShift) & kChannel;
    const u32 b = (color >> kBlueShift) & kChannel;
    // Additive campfire cores are near white in RGB555, unlike the opaque hearth embers.
    constexpr u32 kFireRed = 20u;
    if (mount == FixtureMount::Campfire) return r >= kFireRed && r > g && g >= b;
    switch (lamp) {
    case Lamp::Flame:
        return r >= kFlameRed && g >= kFlameGreen && r > g && g >= b + kSeparation;
    case Lamp::Red:
        return r >= kSignalRed && r > 2u * std::max(g, b);
    case Lamp::Cyan:
        return std::min(g, b) >= kCoolPeak && std::min(g, b) > r + kSeparation;
    case Lamp::Violet:
        return b >= kCoolPeak && b >= r + 2u && r >= g;
    }
    return false;
}

struct FixtureLight {
    u64 owner;
    const FixtureCell* cell;
    f32 x, y, depth;
    u32 count;
    bool lit;

    sdk::LocalLight Project(const PageProjection& view, std::span<const sdk::MeshDraw> meshes,
                            std::span<const sdk::DrawMeta> meta) const noexcept {
        const f32 weight = 1.0f / static_cast<f32>(count);
        // Transparent glass and additive flame panels illuminate the surface behind them.
        const bool receiver_depth = cell->lamp == Lamp::Violet || cell->mount == FixtureMount::Campfire;
        const sdk::Float3 anchor{x * weight, y * weight, CameraDepth(depth * weight)};
        const f32 camera_z = receiver_depth ? FloorDepth(view, meshes, meta, anchor) : anchor.z;
        const auto pos = WorldAtDepth(anchor.x, anchor.y, camera_z, view.focals, view.cam_basis);
        // Tint and reach are independent of facet count. Only fire uses the world's flame flicker.
        auto light = visuals::FixtureProfile(cell->lamp);
        constexpr f32 kBonfireReach = 1.65f;
        constexpr f32 kWickReach = 0.62f;
        constexpr f32 kWickIntensity = 0.50f;
        if (cell->mount == FixtureMount::Campfire) light.radius *= kBonfireReach;
        if (cell->mount == FixtureMount::Candle || cell->mount == FixtureMount::Sconce) {
            light.radius *= kWickReach;
            light.intensity *= kWickIntensity;
        }
        light.x = pos.x;
        light.y = pos.y;
        light.z = pos.z;
        light.radius *= camera_z / view.focals.half_focal_y;
        return light;
    }
};

bool InsideFixture(const FixtureCell& cell, const RecordedPrim& prim, std::span<const RecordedVertex> vertices) {
    if (vertices.size() < kTriangleVertices || cell.page != prim.tpage || cell.clut != prim.clut ||
        cell.semi != prim.semi)
        return false;
    const auto [left, right] = std::ranges::minmax_element(vertices, {}, &RecordedVertex::u);
    const auto [top, bottom] = std::ranges::minmax_element(vertices, {}, &RecordedVertex::v);
    return visuals::FixtureMatchesBounds(cell, left->u, top->v, right->u, bottom->v);
}

bool VisibleFixturePoint(const PageProjection& view, const sdk::ScissorRect& clip, f32 x, f32 y) noexcept {
    const bool visible = x >= 0.0f && x < 1.0f && y >= 0.0f && y < 1.0f;
    if (!visible) return false;
    const auto px = static_cast<i32>(x * static_cast<f32>(view.scissor_w));
    const auto py = static_cast<i32>(y * static_cast<f32>(view.vh));
    return !clip.enabled || (px >= clip.x && px < clip.x + clip.w && py >= clip.y && py < clip.y + clip.h);
}

} // namespace

struct SceneEmitter::PageBatch {
    SceneEmitter& emitter;
    const sdk::HostServiceTable& services;
    VramTextureCache& vram;
    const DisplayPageBuffer& page;
    const PageProjection& view;
    const SpriteCompositionRegistry* composition;
    u64 frame_counter;
    bool use_ui;
    bool hd_lighting;
    bool precise_geometry;

    std::span<const FixtureCell> cells;
    static constexpr usize kMaxFixtures = 8u;
    std::array<FixtureLight, kMaxFixtures> fixtures{};
    usize fixture_count = 0u;

    // STP subpasses and crossed panels can share a lamp. Keep one source per model,
    // even when a crystal is drawn as dozens of individually sorted facets.
    void AddFixture(u64 owner, const FixtureCell& cell, sdk::Float3 point, bool lit) {
        auto active = std::span{fixtures}.first(fixture_count);
        auto it = std::ranges::find(active, owner, &FixtureLight::owner);
        if (it != active.end()) {
            it->x += point.x;
            it->y += point.y;
            it->depth += point.z;
            it->lit |= lit;
            ++it->count;
        } else if (fixture_count < fixtures.size()) {
            fixtures[fixture_count++] = {owner, &cell, point.x, point.y, point.z, 1u, lit};
        }
    }

    void SampleFixture(const PrimDraw& draw, const TexturePass& pass, const FixtureCell& cell, const RecordedVertex& a,
                       const RecordedVertex& b, const RecordedVertex& c) {
        const auto& p = draw.prim;
        const f32 area = (b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x);
        if (!(std::abs(area) >= 1.0f)) return;
        if (!p.raw_tex && BlackVertex(a) && BlackVertex(b) && BlackVertex(c)) return;
        const f32 x = ((a.x + b.x + c.x) / 3.0f + view.wide_margin) / view.vis_w;
        const f32 y = (a.y + b.y + c.y) / (3.0f * view.base_hf);
        if (!VisibleFixturePoint(view, draw.scissor, x, y)) return;
        const u16 texel =
            vram.SampleTexelRgb555(p.tpage, p.clut, p.twin, (a.u + b.u + c.u) / 3.0f, (a.v + b.v + c.v) / 3.0f);
        if (!VisibleTexel(texel, p, pass)) return;
        // A wick moves inside a fixed mount. On glass, only the amethyst facets contribute.
        const bool lit = LitFixtureTexel(cell.lamp, texel);
        if (cell.lamp == Lamp::Violet && !lit) return;
        const f32 vz = emitter.OwnerDepth(p.owner_name, draw.bounds.avg_vz);
        AddFixture(ShadowOwner(p), cell, {x, y, MapViewZToDepthNdc(vz, draw.fallback_depth)}, lit);
    }

    // The crossed fire planes sample different animation frames. The flame core can
    // be dark for one frame, so check the wick neighborhood without moving the mount.
    bool WickLit(const RecordedPrim& p, const TexturePass& pass, FixtureMount mount, f32 u, f32 v) const {
        constexpr i32 kHalfWidth = 2;
        const f32 center_u = std::round(u);
        const f32 center_v = std::round(v);
        for (i32 row = -kHalfWidth; row <= kHalfWidth; ++row) {
            for (i32 col = -kHalfWidth; col <= kHalfWidth; ++col) {
                const auto texel = vram.SampleTexelRgb555(p.tpage, p.clut, p.twin, center_u + static_cast<f32>(col),
                                                          center_v + static_cast<f32>(row));
                if (VisibleTexel(texel, p, pass) && LitFixtureTexel(Lamp::Flame, texel, mount)) return true;
            }
        }
        return false;
    }

    void SampleWick(const PrimDraw& draw, const TexturePass& pass, const FixtureCell& cell,
                    std::span<const RecordedVertex> vertices) {
        const auto& p = draw.prim;
        if (vertices.size() != kQuadVertices) return;
        const auto& a = vertices.front();
        const auto& b = vertices[1];
        const auto& c = vertices[2];
        const auto& d = vertices.back();
        if (!p.raw_tex && std::ranges::all_of(vertices, BlackVertex)) return;
        const f32 area = (b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x);
        if (!(std::abs(area) >= 1.0f) || a.v != b.v || c.v != d.v || a.u != c.u || b.u != d.u) return;
        const f32 mount = visuals::FixtureMountV(cell);
        const f32 down = a.v < c.v ? mount : 1.0f - mount;
        const f32 x = (0.5f * std::lerp(a.x + b.x, c.x + d.x, down) + view.wide_margin) / view.vis_w;
        const f32 y = 0.5f * std::lerp(a.y + b.y, c.y + d.y, down) / view.base_hf;
        if (!VisibleFixturePoint(view, draw.scissor, x, y)) return;
        if (!WickLit(p, pass, cell.mount, 0.5f * (a.u + b.u), std::lerp(a.v, c.v, down))) return;
        const f32 vz = emitter.OwnerDepth(p.owner_name, draw.bounds.avg_vz);
        // Manor sconces are individual tiles. Model faces share one high-word identity.
        const u64 owner = cell.mount == FixtureMount::Sconce ? p.owner_name : ShadowOwner(p);
        AddFixture(owner, cell, {x, y, MapViewZToDepthNdc(vz, draw.fallback_depth)}, true);
    }

    void CollectFixture(const PrimDraw& draw, const TexturePass& pass) {
        const auto& p = draw.prim;
        if (cells.empty() || !p.owner_raised || draw.is_actor || !p.textured ||
            p.bucket != psx::DrawBucket::FieldScene || p.twin != psx::GPURegisters::kDefaultWindow ||
            p.owner_name == 0u)
            return;
        const auto vertices = std::span{page.vertices}.subspan(p.first_vertex, p.vertex_count);
        for (const auto& cell : cells) {
            if (!InsideFixture(cell, p, vertices)) continue;
            if (cell.mount != FixtureMount::Sconce && ShadowOwner(p) == 0u) return;
            if (visuals::HasWick(cell.mount)) {
                SampleWick(draw, pass, cell, vertices);
                return;
            }
            SampleFixture(draw, pass, cell, vertices[0], vertices[1], vertices[2]);
            if (vertices.size() == kQuadVertices)
                SampleFixture(draw, pass, cell, vertices[2], vertices[1], vertices.back());
            return;
        }
    }

    void EmitFixtures() {
        auto active = std::span{fixtures}.first(fixture_count);
        std::ranges::sort(active, {}, &FixtureLight::owner);
        for (const auto& fixture : active) {
            if (fixture.lit)
                emitter.m_flush_lights.push_back(fixture.Project(view, emitter.m_flush_meshes, emitter.m_flush_meta));
        }
    }

    MeshBatchSlice& BeginPass(const PrimDraw& draw, const TexturePass& pass, const sdk::DrawMeta& meta) {
        const auto& scissor = draw.scissor;
        const u32 layer = draw.layer;
        const auto [tex_id, blend, semi_flag, abr_mode, alpha] = pass;
        const bool can_merge = !emitter.m_flush_slices.empty() && emitter.m_flush_slices.back().proto.layer == layer &&
                               emitter.m_flush_slices.back().proto.texture_id == tex_id &&
                               emitter.m_flush_slices.back().proto.blend == blend &&
                               emitter.m_flush_slices.back().proto.semi_transparent == semi_flag &&
                               emitter.m_flush_slices.back().proto.abr_mode == abr_mode &&
                               SameScissor(emitter.m_flush_slices.back().proto.scissor, scissor) &&
                               SameMetaClass(emitter.m_flush_slices.back().meta, meta);
        if (!can_merge) {
            emitter.m_flush_slices.push_back(MeshBatchSlice{
                .vertex_offset = emitter.m_flush_vertices.size(),
                .index_offset = emitter.m_flush_indices.size(),
                .proto = sdk::MeshDraw{.texture_id = tex_id,
                                       .layer = layer,
                                       .blend = blend,
                                       .depth_write = WritesSceneDepth(layer, blend, semi_flag, meta, hd_lighting),
                                       .abr_mode = abr_mode,
                                       .semi_transparent = semi_flag,
                                       .scissor = scissor},
                .meta = meta,
            });
        }
        return emitter.m_flush_slices.back();
    }

    void AppendQuadIndices(MeshBatchSlice& slice, u32 base) {
        auto indices = ::core::QuadTriangleIndices(::core::QuadOrder::Strip);
        std::array<u32, ::core::kQuadTriangleIndexCount> adjusted{};
        std::ranges::transform(indices, adjusted.begin(), [base](u16 index) { return base + index; });
        emitter.m_flush_indices.insert(emitter.m_flush_indices.end(), adjusted.begin(), adjusted.end());
        slice.index_count += ::core::kQuadTriangleIndexCount;
    }

    void AppendPrimitive(const PrimDraw& draw, const TexturePass& pass, const UiSheet* sheet = nullptr) {
        const auto tint = sheet ? sheet->Tint(draw.prim.clut) : sdk::Float3{1, 1, 1};
        CollectFixture(draw, pass);
        auto& slice = BeginPass(draw, pass, draw.meta);
        const auto& prim = draw.prim;
        const auto& meta = draw.meta;
        const bool precise = precise_geometry && !draw.ui_bucket && (!draw.is_actor || prim.owner_anchored) &&
                             !draw.expand_wide_fade && prim.scene_layer != psx::SceneLayer::Overlay;
        const u32 local_base = static_cast<u32>(emitter.m_flush_vertices.size() - slice.vertex_offset);
        const sdk::Float3 normal = (meta.render_class == static_cast<u8>(sdk::RenderClass::Actor))
                                       ? sdk::Float3{0.0f, 0.35f, 0.94f}
                                       : sdk::Float3{0.0f, 1.0f, 0.0f};

        for (u8 i = 0u; i < prim.vertex_count; ++i) {
            const RecordedVertex& rv = page.vertices[static_cast<usize>(prim.first_vertex) + i];
            const f32 y = rv.y + (precise ? rv.sub_y : 0.0f);
            f32 sx = (rv.x + (precise ? rv.sub_x : 0.0f) + view.wide_margin) / view.vis_w;
            if (draw.expand_wide_fade) {
                if (rv.x <= 1.0f)
                    sx = 0.0f;
                else if (rv.x >= view.base_wf - 1.0f)
                    sx = 1.0f;
            }
            const f32 eff_vz = ((meta.flags & contract::kDrawMetaFlagScreenSupport) != 0u &&
                                meta.render_class == static_cast<u8>(sdk::RenderClass::Actor))
                                   ? emitter.SupportDepth(ShadowOwner(prim), prim.owner_name, rv.view_z)
                                   : emitter.OwnerDepth(prim.owner_name, rv.view_z);
            const sdk::Float3 world_pos = UnprojectScreenToWorld(
                sx, y / view.base_hf, MapViewZToDepthNdc(eff_vz, draw.fallback_depth), view.focals, view.cam_basis);
            const f32 inv_col = prim.textured ? (1.0f / 128.0f) : (1.0f / 255.0f);
            sdk::ColorRGBA col =
                (prim.textured && prim.raw_tex)
                    ? sdk::ColorRGBA{1.0f, 1.0f, 1.0f, pass.alpha}
                    : sdk::ColorRGBA{static_cast<f32>(rv.r) * inv_col, static_cast<f32>(rv.g) * inv_col,
                                     static_cast<f32>(rv.b) * inv_col, pass.alpha};
            col.r *= tint.x;
            col.g *= tint.y;
            col.b *= tint.z;
            sdk::Float2 uv =
                prim.textured ? sdk::Float2{rv.u * kInvPageDim, rv.v * kInvPageDim} : sdk::Float2{0.5f, 0.5f};
            if (sheet) uv = sheet->Map(rv);
            emitter.m_flush_vertices.push_back(sdk::MeshVertex{world_pos, uv, col, normal});
        }

        if (prim.vertex_count == kTriangleVertices) {
            emitter.m_flush_indices.insert(emitter.m_flush_indices.end(),
                                           {local_base, local_base + 1u, local_base + 2u});
            slice.index_count += kTriangleVertices;
        } else {
            AppendQuadIndices(slice, local_base);
        }
        slice.vertex_count += prim.vertex_count;
    }
    bool ResolveParts(const PrimDraw& draw) {
        const auto& prim = draw.prim;
        if (!composition || !draw.is_actor || !prim.textured || draw.ui_bucket || prim.vertex_count != kQuadVertices ||
            prim.sprite_meta_idx >= page.sprite_metas.size())
            return false;
        const auto& bounds = draw.bounds;
        const auto& sm = page.sprite_metas[prim.sprite_meta_idx];
        const auto& v0 = page.vertices[prim.first_vertex];
        const auto& v1 = page.vertices[prim.first_vertex + 1u];
        const auto& v2 = page.vertices[prim.first_vertex + 2u];
        const f32 tr = prim.raw_tex ? 1.0f : (static_cast<f32>(v0.r) / 128.0f);
        const f32 tg = prim.raw_tex ? 1.0f : (static_cast<f32>(v0.g) / 128.0f);
        const f32 tb = prim.raw_tex ? 1.0f : (static_cast<f32>(v0.b) / 128.0f);
        const f32 owner_vz = emitter.OwnerDepth(prim.owner_name, bounds.avg_vz);
        const SpriteComposeContext comp_ctx{
            .state = sm.state,
            .owner_name = prim.owner_name,
            .tpage = prim.tpage,
            .clut = prim.clut,
            .parent_w = static_cast<i16>(std::lround(std::max(1.0f, bounds.max_lx - bounds.min_lx))),
            .parent_h = static_cast<i16>(std::lround(std::max(1.0f, bounds.max_ly - bounds.min_ly))),
            .flipped_x = (v1.u < v0.u),
            .flipped_y = (v2.v < v0.v),
            .vanilla = false,
            .entity = SpriteEntityAttributes{
                .owner_name = prim.owner_name,
                .tpage = prim.tpage,
                .clut = prim.clut,
                .tint_r = tr,
                .tint_g = tg,
                .tint_b = tb,
                .hit_flash = std::clamp((std::max({tr, tg, tb}) - 1.05f) * 0.85f, 0.0f, 1.0f),
                .fade_alpha = prim.semi ? SemiAbrEffectiveAlpha(draw.abr) : 1.0f,
                .view_z = owner_vz,
                .support_y = prim.support_y,
                .battle_role = prim.battle_role,
                .flipped_x = (v1.u < v0.u),
                .flipped_y = (v2.v < v0.v),
            }};
        composition->Resolve(comp_ctx, emitter.m_resolved_comp);

        return !emitter.m_resolved_comp.parts.empty() || emitter.m_resolved_comp.suppress_parent;
    }

    void AppendPart(const PrimDraw& draw, const ComposedSpritePart& part, u64 texture_id) {
        auto part_meta = draw.meta;
        if ((part.inherit_flags & kSpriteInheritShadow) == 0u) {
            part_meta.flags &= static_cast<u8>(~(contract::kDrawMetaFlagScreenSupport | sdk::kDrawMetaFlagGrounded));
        }
        auto& s = BeginPass(draw, {texture_id}, part_meta);
        const u32 lb = static_cast<u32>(emitter.m_flush_vertices.size() - s.vertex_offset);
        const f32 x0 = draw.bounds.min_lx + part.draw_x;
        const f32 y0 = draw.bounds.min_ly + part.draw_y;
        const f32 x1 = x0 + static_cast<f32>(part.w);
        const f32 y1 = y0 + static_cast<f32>(part.h);
        const f32 u0 = static_cast<f32>(part.flipped_x ? (part.u + part.w) : part.u) * kInvPageDim;
        const f32 u1 = static_cast<f32>(part.flipped_x ? part.u : (part.u + part.w)) * kInvPageDim;
        const f32 v0 = static_cast<f32>(part.flipped_y ? (part.v + part.h) : part.v) * kInvPageDim;
        const f32 v1 = static_cast<f32>(part.flipped_y ? part.v : (part.v + part.h)) * kInvPageDim;
        const f32 fl = std::clamp(part.hit_flash, 0.0f, 1.0f);
        const sdk::ColorRGBA c{part.tint_r + (1.0f - part.tint_r) * fl, part.tint_g + (1.0f - part.tint_g) * fl,
                               part.tint_b + (1.0f - part.tint_b) * fl, std::clamp(part.alpha, 0.0f, 1.0f)};
        const f32 d_ndc =
            std::clamp(MapViewZToDepthNdc(part.view_z, draw.fallback_depth) - static_cast<f32>(part.z_bias) * 1e-4f,
                       kMinDepthNdc, kMaxDepthNdc);
        const sdk::Float3 n{0.0f, 0.35f, 0.94f};
        const std::array<std::pair<sdk::Float2, sdk::Float2>, 4u> corners{{
            {{x0, y0}, {u0, v0}},
            {{x1, y0}, {u1, v0}},
            {{x0, y1}, {u0, v1}},
            {{x1, y1}, {u1, v1}},
        }};
        for (const auto& [xy, uv] : corners) {
            emitter.m_flush_vertices.push_back(
                {UnprojectScreenToWorld((xy.x + view.wide_margin) / view.vis_w, xy.y / view.base_hf, d_ndc, view.focals,
                                        view.cam_basis),
                 uv, c, n});
        }
        AppendQuadIndices(s, lb);
        s.vertex_count += kQuadVertices;
    }

    void AppendParts(const PrimDraw& draw, psx::SpriteLayer layer) {
        const auto& prim = draw.prim;
        for (const auto& part : emitter.m_resolved_comp.parts) {
            if (part.layer != layer || part.w == 0 || !part.h) continue;
            const auto slot = vram.ResolveTexture(services, part.tpage, part.clut, prim.twin, StpMaskMode::AllOpaque,
                                                  {}, frame_counter);
            if (slot) AppendPart(draw, part, slot->tex_id);
        }
    }

    bool AppendUi(const PrimDraw& draw) {
        if (!use_ui || !draw.ui_bucket) return false;
        if (!emitter.m_ui_loaded) emitter.LoadUi(services);
        const auto* sheet = emitter.FindUi(page, draw.prim);
        if (!sheet) return false;
        AppendPrimitive(draw, {sheet->texture}, sheet);
        return true;
    }

    void AppendParent(const PrimDraw& draw, psx::HiddenSlots hidden) {
        const auto& prim = draw.prim;
        const auto resolve = [&](StpMaskMode mode) {
            return vram.ResolveTexture(services, prim.tpage, prim.clut, prim.twin, mode, hidden, frame_counter);
        };
        const auto translucent = [&](u64 id) {
            return TexturePass{id, MapAbrToBlend(draw.abr), true, draw.abr, SemiVertexAlpha(draw.abr)};
        };
        if (!prim.textured) {
            AppendPrimitive(draw, prim.semi ? translucent(kWhiteTextureId)
                                            : TexturePass{kWhiteTextureId, sdk::kBlendAlpha, false, draw.abr});
            return;
        }
        if (AppendUi(draw)) return;
        if (!prim.semi) {
            if (const auto slot = resolve(StpMaskMode::AllOpaque)) AppendPrimitive(draw, {slot->tex_id});
            return;
        }
        const auto blended = resolve(StpMaskMode::Stp1Only);
        if (!blended) return;
        if (blended->has_stp0) {
            if (const auto opaque = resolve(StpMaskMode::Stp0Only)) AppendPrimitive(draw, {opaque->tex_id});
        }
        if (blended->has_stp1) AppendPrimitive(draw, translucent(blended->tex_id));
    }

    PrimDraw Prepare(const RecordedPrim& prim, usize index) const {
        const auto bounds = MeasurePrimitive(prim, page);
        const u32 layer = hd_lighting && IsFieldReaction(prim, page) ? kLayerInactive
                                                                     : LayerForPrimitive(prim.bucket, prim.scene_layer);
        const u8 abr = static_cast<u8>((prim.tpage >> 5u) & 3u);
        const usize total = page.prims.size();
        const f32 order = total > 1u ? static_cast<f32>(index) / static_cast<f32>(total - 1u) : 0.0f;
        constexpr f32 kPainterBack = 0.90f;
        constexpr f32 kPainterRange = 0.80f;
        PrimDraw draw{.prim = prim,
                      .bounds = bounds,
                      .layer = layer,
                      .abr = abr,
                      .ui_bucket = layer >= kLayerInactive,
                      .is_actor = prim.owner_anchored || prim.owner_sprite || prim.battle_role != 0u,
                      .is_additive_effect = layer < kLayerInactive && prim.semi && abr == 1u,
                      .expand_wide_fade = CoversWideViewport(prim, bounds, view),
                      .fallback_depth = kPainterBack - order * kPainterRange,
                      .scissor = ResolvePrimScissor(prim, view),
                      .meta = {}};
        draw.meta = BuildPrimDrawMeta(draw, view, page);
        if (hd_lighting) emitter.SetShadowMeta(draw.meta, prim, view.base_hf);
        if ((draw.meta.flags & contract::kDrawMetaFlagScreenSupport) != 0u &&
            prim.bucket == psx::DrawBucket::FieldScene && prim.owner_anchored &&
            prim.sprite_meta_idx < page.sprite_metas.size()) {
            const auto& sprite = page.sprite_metas[prim.sprite_meta_idx];
            contract::SetScreenSupportX(draw.meta, (sprite.anchor_x + sprite.motion_x + view.wide_margin) / view.vis_w);
        }
        return draw;
    }

    void AppendBackground(const EmitFrameContext& ctx) {
        const i32 bg_src_x = page.prims.empty() ? ctx.gpu.disp_x : 0;
        const i32 bg_src_y = page.prims.empty() ? ctx.gpu.disp_y : page.origin_y;
        if ((page.has_direct_vram_bg || page.prims.empty()) &&
            vram.UploadDisplayTexture(services, false, bg_src_x, bg_src_y, view.base_w, view.base_h)) {
            const u32 bg_layer = (page.prims.empty() && !page.has_field_env) ? kLayerGameUi : 0u;
            emitter.m_flush_sprites.push_back(MakeScreenQuadSprite(
                view.wide_margin / view.vis_w, view.base_wf / view.vis_w, kDisplayVramTextureId, bg_layer));
        }
    }

    void AppendPage(bool projected, bool suppress_native_ui) {
        auto next = projected ? page.projected_ui.begin() : page.projected_ui.end();
        const bool replace_shadows = hd_lighting && sdk::SupportsShadowCasters(&services);
        for (usize index = 0; index < page.prims.size(); ++index) {
            if (next != page.projected_ui.end() && *next == index) {
                ++next;
                continue;
            }
            const auto& prim = page.prims[index];
            if (prim.vertex_count < kTriangleVertices || prim.vertex_count > kQuadVertices ||
                prim.first_vertex > page.vertices.size() ||
                prim.vertex_count > page.vertices.size() - prim.first_vertex)
                continue;
            if (suppress_native_ui && IsNativeUI(prim)) continue;
            const auto draw = Prepare(prim, index);
            const auto hidden = replace_shadows && draw.meta.render_class == static_cast<u8>(sdk::RenderClass::Actor)
                                    ? prim.painted_shadow
                                    : psx::HiddenSlots{};
            if (!ResolveParts(draw)) {
                AppendParent(draw, hidden);
                continue;
            }
            AppendParts(draw, psx::SpriteLayer::Behind);
            if (!emitter.m_resolved_comp.suppress_parent) AppendParent(draw, hidden);
            AppendParts(draw, psx::SpriteLayer::Replace);
            AppendParts(draw, psx::SpriteLayer::Front);
            AppendParts(draw, psx::SpriteLayer::Overlay);
        }
    }
};

void SceneEmitter::FinalizeMeshes() {
    m_flush_meshes.reserve(m_flush_slices.size());
    m_flush_meta.reserve(m_flush_slices.size());
    for (const auto& slice : m_flush_slices) {
        if (slice.vertex_count == 0u || slice.index_count == 0u) continue;
        sdk::MeshDraw draw = slice.proto;
        draw.vertices = m_flush_vertices.data() + slice.vertex_offset;
        draw.vertex_count = slice.vertex_count;
        draw.indices = m_flush_indices.data() + slice.index_offset;
        draw.index_count = slice.index_count;
        m_flush_meshes.push_back(draw);
        m_flush_meta.push_back(slice.meta);
    }
}

const SpriteCompositionRegistry* SceneEmitter::ActiveComposition(const EnhancementPolicy& policy) const {
    if (!policy.sprite_composition || !m_diag.sprite_extensions_enabled) return nullptr;
    const auto* registry = m_sprite_registry ? m_sprite_registry : &ActiveSpriteCompositionRegistry();
    return registry->IsEnabled() && registry->RuleCount() > 0u ? registry : nullptr;
}

void SceneEmitter::FlushToEngine(const sdk::HostServiceTable& services, VramTextureCache& vram,
                                 const EmitFrameContext& ctx) {
    if (!sdk::SupportsRender(&services)) return;
    const u32 vw = ctx.viewport_w > 0u ? ctx.viewport_w : 1280u;
    const u32 vh = ctx.viewport_h > 0u ? ctx.viewport_h : 720u;

    m_flush_lights.clear();
    m_flush_vertices.clear();
    m_flush_indices.clear();
    m_flush_slices.clear();
    m_flush_meshes.clear();
    m_flush_meta.clear();
    m_flush_sprites.clear();

    if (!ctx.gpu.disp_on && !ctx.movie_frame.active) {
        const sdk::SceneEnvironment blank_env = MakeNeutralEnv();
        if (services.render->set_environment) (void)services.render->set_environment(services.host, &blank_env);
        (void)sdk::SubmitVfxCues(&services, {});
        SubmitLists(services, blank_env.clear_color);
        ctx.last_primitive_count = 0u;
        return;
    }

    if (ctx.movie_frame.active || ctx.gpu.display_rgb24) {
        SubmitMovie(services, vram, ctx, static_cast<f32>(vw) / static_cast<f32>(vh));
        return;
    }

    DisplayPageBuffer& page = ctx.page;
    page.dirty_since_present = false;

    const auto& policy = m_diag.vanilla ? kVanillaPolicy : ctx.policy;
    AdvanceCameraEpoch(ctx);
    const auto view = ProjectPage(ctx, policy, vw, vh);
    const auto camera = MakeScreenCamera(ctx.camera_cut_epoch, view.wide_viewport, view.pitch);
    if (services.render->set_camera) (void)services.render->set_camera(services.host, &camera);
    vram.EnsureWhiteTexture(services);
    PageBatch batch{
        *this,
        services,
        vram,
        page,
        view,
        ActiveComposition(policy),
        ctx.frame_counter,
        !policy.IsVanilla(),
        policy.hd_lighting,
        !policy.IsVanilla() && (services.capability_flags & sdk::kServiceCapPreciseGeometry) != 0u,
        FieldFixtures(page, policy.hd_lighting && !policy.IsVanilla() && m_diag.lighting_enabled &&
                                sdk::SupportsLocalLights(&services)),
    };
    batch.AppendBackground(ctx);
    BuildOwnerSupports(vram, ctx, policy.hd_lighting);
    const u32 document_mask = VisibleDocumentMask(services, policy);
    const bool projected = (document_mask & page.projected_ui_mask) != 0u;
    batch.AppendPage(projected, !projected && HookSystem::ShouldSuppressNativeUiLayer(document_mask));
    FinalizeMeshes();
    batch.EmitFixtures();
    SubmitEnvironmentAndAux(services, ctx, policy, view);
    SubmitLists(services, page.clear_color);
    ctx.last_primitive_count = page.prims.size();
}

} // namespace bof3::bridge
