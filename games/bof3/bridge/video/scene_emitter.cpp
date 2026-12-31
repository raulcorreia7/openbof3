#include "games/bof3/bridge/video/scene_emitter.hpp"

#include <engine/core/hash.hpp>

#include "games/bof3/bridge/ext/hook_bridge.hpp"
#include "games/bof3/bridge/scene/scene_hooks.hpp"

#include <algorithm>
#include <array>
#include <cmath>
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
constexpr u32 kLayerInactive = 10u;
constexpr u32 kLayerGameUi = 11u;
constexpr u32 kLayerBackdrop = 1u;
constexpr u32 kVfxCueKindCombat = 1u;
constexpr u32 kVfxCueKindStatusAura = 2u;
constexpr u32 kVfxCueFlagHasTrajectory = 1u << 2u;
constexpr u32 kVfxCueFlagNormalizedCoords = 1u << 3u;
constexpr u32 kLocalLightFlagCastsShadow = 1u;
constexpr u32 kAuraOwnerKeyMask28 = 0x0FFF'FFFFu;
constexpr usize kRetailAbilityCount = 228u;
constexpr u8 kReservedSpellMotif = 0xFFu;

struct SpellVisualRecipe {
    u8 motif_id = kReservedSpellMotif;
    sdk::ColorRGBA color{0.75f, 0.55f, 1.0f, 1.0f};
    f32 radius_vh = 0.0f;
    f32 intensity = 0.0f;
    u8 level = 2u;
    bool casts_shadow = false;
    bool has_trajectory = false;
    AuraAction action = AuraAction::Cast;
};

[[nodiscard]] consteval std::array<SpellVisualRecipe, kRetailAbilityCount> BuildSpellVisualRecipes() noexcept {
    std::array<SpellVisualRecipe, kRetailAbilityCount> table{};
    std::array<bool, kRetailAbilityCount> assigned{};
    const auto set_one = [&](usize id, SpellVisualRecipe r) {
        if (id < kRetailAbilityCount) {
            table[id] = r;
            assigned[id] = true;
        }
    };
    const auto set_list = [&](std::initializer_list<usize> ids, SpellVisualRecipe r) {
        for (usize id : ids) set_one(id, r);
    };
    const auto set_range = [&](usize lo, usize hi, SpellVisualRecipe r) {
        for (usize id = lo; id <= hi; ++id) set_one(id, r);
    };

    constexpr SpellVisualRecipe kReserved{};
    constexpr SpellVisualRecipe kHeavySlam{2u,    {0.92f, 0.72f, 0.38f, 1.0f}, 0.22f, 0.65f, 2u, true,
                                           false, AuraAction::Strike};
    constexpr SpellVisualRecipe kSlashArc{0u,   {1.00f, 0.86f, 0.58f, 1.0f}, 0.20f, 0.62f, 2u, false,
                                          true, AuraAction::Strike};
    constexpr SpellVisualRecipe kClawRend{1u,   {1.00f, 0.55f, 0.32f, 1.0f}, 0.22f, 0.72f, 2u, false,
                                          true, AuraAction::Strike};
    constexpr SpellVisualRecipe kParryFlash{
        3u, {0.92f, 0.96f, 1.00f, 1.0f}, 0.16f, 0.55f, 1u, false, false, AuraAction::Guard};
    constexpr SpellVisualRecipe kMindSpirit{4u, {0.78f, 0.52f, 1.00f, 1.0f}, 0.24f, 0.85f, 2u, true, true};
    constexpr SpellVisualRecipe kStatusSpiral{21u, {0.74f, 0.52f, 0.96f, 1.0f}, 0.18f, 0.45f, 1u, false, false};
    constexpr SpellVisualRecipe kVenomCloud{20u, {0.48f, 0.90f, 0.38f, 1.0f}, 0.20f, 0.42f, 1u, false, false};
    constexpr SpellVisualRecipe kDrainSiphon{23u, {0.82f, 0.54f, 1.00f, 1.0f}, 0.24f, 0.78f, 2u, true, true};
    constexpr SpellVisualRecipe kStanceFocus{
        19u, {0.55f, 0.88f, 1.00f, 1.0f}, 0.0f, 0.0f, 1u, false, false, AuraAction::Focus};
    constexpr SpellVisualRecipe kStatBuff{17u, {1.00f, 0.74f, 0.42f, 1.0f}, 0.20f, 0.52f, 1u, false, false};
    constexpr SpellVisualRecipe kWardBarrier{
        18u, {0.54f, 0.86f, 1.00f, 1.0f}, 0.22f, 0.60f, 2u, false, false, AuraAction::Guard};
    constexpr SpellVisualRecipe kHealBloom{
        15u, {0.56f, 1.00f, 0.76f, 1.0f}, 0.24f, 0.72f, 2u, false, false, AuraAction::Heal};
    constexpr SpellVisualRecipe kRevivePillar{
        16u, {1.00f, 0.96f, 0.78f, 1.0f}, 0.30f, 1.05f, 3u, true, false, AuraAction::Heal};
    constexpr SpellVisualRecipe kFireBurst{5u, {1.00f, 0.46f, 0.14f, 1.0f}, 0.28f, 1.05f, 2u, true, true};
    constexpr SpellVisualRecipe kInfernoPillar{6u, {1.00f, 0.52f, 0.16f, 1.0f}, 0.34f, 1.28f, 3u, true, false};
    constexpr SpellVisualRecipe kIceNova{7u, {0.42f, 0.84f, 1.00f, 1.0f}, 0.28f, 0.96f, 2u, true, false};
    constexpr SpellVisualRecipe kThunderStrike{8u, {1.00f, 0.92f, 0.42f, 1.0f}, 0.30f, 1.18f, 3u, true, true};
    constexpr SpellVisualRecipe kWindCyclone{9u, {0.66f, 0.96f, 0.72f, 1.0f}, 0.26f, 0.78f, 2u, true, true};
    constexpr SpellVisualRecipe kWarmWind{9u, {0.98f, 0.76f, 0.42f, 1.0f}, 0.28f, 0.88f, 2u, true, true};
    constexpr SpellVisualRecipe kEarthQuake{10u, {0.88f, 0.66f, 0.34f, 1.0f}, 0.30f, 0.92f, 2u, true, false};
    constexpr SpellVisualRecipe kTidalSurge{11u, {0.34f, 0.86f, 1.00f, 1.0f}, 0.28f, 0.90f, 2u, true, true};
    constexpr SpellVisualRecipe kHolyRadiance{12u, {1.00f, 0.94f, 0.78f, 1.0f}, 0.32f, 1.32f, 3u, true, true};
    constexpr SpellVisualRecipe kDarkVoid{13u, {0.68f, 0.42f, 0.98f, 1.0f}, 0.28f, 0.86f, 2u, true, false};
    constexpr SpellVisualRecipe kBreathFire{14u,  {1.00f, 0.48f, 0.16f, 1.0f}, 0.30f, 1.12f, 3u, true,
                                            true, AuraAction::Breath};
    constexpr SpellVisualRecipe kBreathIce{14u,  {0.42f, 0.84f, 1.00f, 1.0f}, 0.30f, 1.04f, 3u, true,
                                           true, AuraAction::Breath};
    constexpr SpellVisualRecipe kBreathThunder{14u,  {1.00f, 0.92f, 0.44f, 1.0f}, 0.30f, 1.14f, 3u, true,
                                               true, AuraAction::Breath};
    constexpr SpellVisualRecipe kBreathHoly{14u,  {1.00f, 0.95f, 0.80f, 1.0f}, 0.32f, 1.24f, 3u, true,
                                            true, AuraAction::Breath};
    constexpr SpellVisualRecipe kBreathDark{14u,  {0.68f, 0.44f, 0.98f, 1.0f}, 0.28f, 0.92f, 3u, true,
                                            true, AuraAction::Breath};
    constexpr SpellVisualRecipe kBreathEarth{14u,  {0.88f, 0.68f, 0.36f, 1.0f}, 0.28f, 0.96f, 3u, true,
                                             true, AuraAction::Breath};
    constexpr SpellVisualRecipe kBreathGeneric{14u,  {0.72f, 0.94f, 0.76f, 1.0f}, 0.28f, 0.96f, 2u, true,
                                               true, AuraAction::Breath};
    constexpr SpellVisualRecipe kEyeBeam{
        14u, {1.00f, 0.24f, 0.16f, 1.0f}, 0.30f, 1.26f, 3u, true, true, AuraAction::Beam};
    constexpr SpellVisualRecipe kSonicPulse{22u, {0.68f, 0.90f, 1.00f, 1.0f}, 0.22f, 0.54f, 2u, false, false};
    constexpr SpellVisualRecipe kTransformShift{24u,   {1.00f, 0.82f, 0.46f, 1.0f}, 0.32f, 1.18f, 3u, true,
                                                false, AuraAction::Transform};
    constexpr SpellVisualRecipe kMeteor{10u, {1.00f, 0.54f, 0.20f, 1.0f}, 0.36f, 1.34f, 3u, true, true};

    set_list({0u, 25u, 80u, 127u}, kReserved);
    set_range(111u, 113u, kReserved);
    set_range(145u, 148u, kReserved);
    set_range(213u, 214u, kReserved);

    set_list({1u, 13u, 14u, 20u, 21u, 116u, 128u, 154u, 160u, 161u, 165u, 170u}, kHeavySlam);
    set_list({2u, 3u, 11u, 12u, 15u, 16u, 45u, 57u, 119u, 140u, 141u, 164u}, kSlashArc);
    set_range(133u, 136u, kClawRend);
    set_one(26u, kParryFlash);
    set_list({6u, 7u, 17u, 22u, 37u, 138u, 172u}, kMindSpirit);
    set_list({8u, 10u, 27u, 30u, 31u, 44u, 52u, 69u, 139u, 152u, 158u, 159u, 173u, 225u}, kStatusSpiral);
    set_range(87u, 90u, kStatusSpiral);
    set_range(107u, 109u, kStatusSpiral);
    set_range(189u, 192u, kStatusSpiral);
    set_range(209u, 211u, kStatusSpiral);
    set_list({9u, 50u, 130u}, kVenomCloud);
    set_list({28u, 32u, 78u, 79u, 142u, 162u, 182u, 183u}, kDrainSiphon);
    set_list({23u, 24u, 36u, 39u, 40u, 42u, 60u, 61u, 65u, 68u, 163u, 166u, 216u}, kStanceFocus);
    set_list({18u, 19u, 34u, 35u, 41u, 62u, 84u, 85u, 167u, 186u, 187u}, kStatBuff);
    set_list({43u, 58u, 82u, 83u, 86u, 153u, 184u, 185u, 188u}, kWardBarrier);
    set_list({33u, 115u, 117u, 168u, 215u}, kHealBloom);
    set_range(70u, 75u, kHealBloom);
    set_range(174u, 179u, kHealBloom);
    set_list({76u, 77u, 169u, 180u, 181u}, kRevivePillar);
    set_list({5u, 55u, 91u, 92u, 114u, 118u, 155u, 193u, 194u, 222u}, kFireBurst);
    set_list({53u, 93u, 137u, 144u, 195u}, kInfernoPillar);
    set_list({49u, 67u, 94u, 95u, 96u, 196u, 197u, 198u}, kIceNova);
    set_list({4u, 97u, 98u, 99u, 143u, 199u, 200u, 201u}, kThunderStrike);
    set_list({29u, 59u, 100u, 101u, 202u, 203u, 223u, 224u}, kWindCyclone);
    set_list({103u, 104u, 205u, 206u}, kWarmWind);
    set_list({102u, 204u}, kEarthQuake);
    set_list({66u, 149u}, kTidalSurge);
    set_list({105u, 156u, 157u, 207u}, kHolyRadiance);
    set_list({56u, 63u, 106u, 129u, 171u, 208u}, kDarkVoid);
    set_list({46u, 122u, 219u}, kBreathFire);
    set_list({47u, 123u}, kBreathIce);
    set_one(124u, kBreathThunder);
    set_one(125u, kBreathHoly);
    set_list({126u, 132u}, kBreathDark);
    set_list({220u, 221u}, kBreathEarth);
    set_list({48u, 51u, 81u, 120u, 121u, 131u, 218u}, kBreathGeneric);
    set_one(150u, kEyeBeam);
    set_list({38u, 54u}, kSonicPulse);
    set_list({64u, 151u, 217u}, kTransformShift);
    set_list({110u, 212u, 226u, 227u}, kMeteor);

    for (usize i = 0u; i < kRetailAbilityCount; ++i) {
        if (!assigned[i]) {
            // Trigger a compile error if any retail ability slot 0..227 is uncovered.
            table[kRetailAbilityCount] = kReserved;
        }
    }
    return table;
}

constexpr std::array<SpellVisualRecipe, kRetailAbilityCount> kSpellVisualRecipes = BuildSpellVisualRecipes();

[[nodiscard]] SpellVisualRecipe ResolveSpellVisualRecipe(u16 ability_id) noexcept {
    if (ability_id < kRetailAbilityCount) return kSpellVisualRecipes[ability_id];
    return {};
}

[[nodiscard]] f32 DeriveStableAuraPhase(u32 identity) noexcept {
    const u64 h =
        ::core::Fnv1a64MixU64(::core::kFnv1a64OffsetBasis, static_cast<u64>(identity) ^ 0x9E3779B97F4A7C15ULL);
    constexpr double kInv24 = 1.0 / 16777216.0;
    return static_cast<f32>((static_cast<double>(h & 0x00FF'FFFFULL) * kInv24) * (2.0 * std::numbers::pi));
}

[[nodiscard]] u32 PackStatusAuraFlags(u32 rgb24, u8 kind, bool is_enemy) noexcept {
    return (rgb24 & 0x00FF'FFFFu) | ((static_cast<u32>(kind) & 0x0Fu) << 24u) | (is_enemy ? (1u << 28u) : 0u);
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

[[nodiscard]] usize ClipPolyToRect(std::array<ClipVert, 16u>& pts, usize count, f32 x0, f32 x1, f32 y0,
                                   f32 y1) noexcept {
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
                    if (r > t0) t0 = r;
                } else {
                    if (r < t0) return 0u;
                    if (r < t1) t1 = r;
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
    std::array<ClipVert, 16u> tmp{};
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

[[nodiscard]] LiveEffectCentroid MeasureLiveBattleEffectCentroid(const DisplayPageBuffer& page, f32 clip_x0,
                                                                 f32 clip_x1, f32 clip_y0, f32 clip_y1) noexcept {
    f32 sum_x = 0.0f;
    f32 sum_y = 0.0f;
    f32 sum_z = 0.0f;
    f32 sum_w = 0.0f;
    for (const RecordedPrim& p : page.prims) {
        if (p.vertex_count < 2u || p.vertex_count > 4u ||
            static_cast<usize>(p.first_vertex) + p.vertex_count > page.vertices.size()) {
            continue;
        }
        const u32 abr = (static_cast<u32>(p.tpage) >> 5u) & 3u;
        const bool is_ui_additive_fx = p.bucket == psx::DrawBucket::GameUI && !p.textured && p.semi && abr == 1u;
        const bool is_fx = p.bucket == psx::DrawBucket::Effect || p.bucket == psx::DrawBucket::EffectFront ||
                           is_ui_additive_fx ||
                           (p.semi && abr == 1u && p.bucket != psx::DrawBucket::GameUI &&
                            p.bucket != psx::DrawBucket::TopFade && p.bucket != psx::DrawBucket::Backdrop);
        if (!is_fx) continue;

        std::array<ClipVert, 16u> poly{};
        for (u8 i = 0u; i < p.vertex_count; ++i) {
            const auto& v = page.vertices[static_cast<usize>(p.first_vertex) + i];
            poly[i] = {v.x, v.y, v.view_z};
        }
        // PS1 quad vertex order is TL, TR, BL, BR (Z-order); reorder to perimeter TL, TR, BR, BL before clipping.
        if (p.vertex_count == 4u) std::swap(poly[2], poly[3]);
        const usize clipped_n = ClipPolyToRect(poly, p.vertex_count, clip_x0, clip_x1, clip_y0, clip_y1);
        if (clipped_n < 2u) continue;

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
        if ((max_x - min_x) > 260.0f && (max_y - min_y) > 180.0f) continue;
        const f32 inv_n = 1.0f / static_cast<f32>(clipped_n);
        const f32 area_w = std::clamp((max_x - min_x) * (max_y - min_y), 4.0f, 4096.0f);
        sum_x += (cx * inv_n) * area_w;
        sum_y += (cy * inv_n) * area_w;
        sum_z += (cz * inv_n) * area_w;
        sum_w += area_w;
    }
    if (sum_w <= 0.0f) return {};
    return LiveEffectCentroid{.x = sum_x / sum_w, .y = sum_y / sum_w, .view_z = sum_z / sum_w, .valid = true};
}

[[nodiscard]] constexpr u8 MapAbrToBlend(u32 abr) noexcept {
    constexpr std::array<u8, 4u> kMap{sdk::kBlendAlpha, sdk::kBlendAdditive, sdk::kBlendSubtractive,
                                      sdk::kBlendQuarterAdditive};
    return kMap[abr & 3u];
}

// Vertex alpha factor for PS1 semi-transparent ABR modes (0: 0.5*B+0.5*F, 1: B+F, 2: B-F, 3: B+0.25*F).
// Note: BlendMode::QuarterAdditive applies the 0.25x factor in ApplyBlendColor, so mesh draws pass 1.0f
// while sprite metadata (fade_alpha) uses SemiAbrEffectiveAlpha directly to avoid double-scaling to 0.0625f.
[[nodiscard]] constexpr f32 SemiVertexAlpha(u32 abr) noexcept {
    return (abr & 3u) == 0u ? 0.5f : 1.0f;
}

[[nodiscard]] constexpr f32 SemiAbrEffectiveAlpha(u32 abr) noexcept {
    constexpr std::array<f32, 4u> kAlpha{0.5f, 1.0f, 1.0f, 0.25f};
    return kAlpha[abr & 3u];
}

[[nodiscard]] constexpr u32 LayerForPrimitive(psx::DrawBucket bucket, psx::SceneLayer scene_layer) noexcept {
    constexpr std::array<u32, 8u> kBucketLayers{15u, kLayerGameUi, 6u, 5u, 4u, 3u, 2u, 1u};
    const auto idx = static_cast<usize>(bucket);
    if (idx < kBucketLayers.size()) return kBucketLayers[idx];
    return scene_layer == psx::SceneLayer::Overlay ? kLayerGameUi
                                                   : (scene_layer == psx::SceneLayer::World ? 3u : kLayerInactive);
}

[[nodiscard]] constexpr bool SameScissor(const sdk::ScissorRect& a, const sdk::ScissorRect& b) noexcept {
    if (a.enabled != b.enabled) return false;
    return !a.enabled || (a.x == b.x && a.y == b.y && a.w == b.w && a.h == b.h);
}

// Opaque world terrain, raised props, and actors write receiver depth for the cascaded sun shadows.
// Depth testing stays off so the retail GP0 painter's order resolves coplanar decals and sprites; the
// depth buffer then holds the frontmost painted surface. Backdrops, UI, effects, water, and every
// semi-transparent pass never write depth, and vanilla (no HD lighting) never writes depth at all.
[[nodiscard]] constexpr bool WritesSceneDepth(u32 layer, u8 blend, bool semi_flag, const sdk::DrawMeta& meta,
                                              bool hd_lighting) noexcept {
    if (!hd_lighting || semi_flag || blend != sdk::kBlendAlpha || layer == kLayerBackdrop || layer >= kLayerInactive) {
        return false;
    }
    const auto render_class = static_cast<sdk::RenderClass>(meta.render_class);
    return render_class == sdk::RenderClass::Terrain || render_class == sdk::RenderClass::RaisedProp ||
           render_class == sdk::RenderClass::Actor;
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

void ExtendSupport(const VramTextureCache& vram, const DisplayPageBuffer& page, const RecordedPrim& p, f32& row) {
    const auto* v = page.vertices.data() + p.first_vertex;
    // A native origin can lie inside the torso. Scan only rows below the current support,
    // respecting palette holes and the same mirrored UV endpoints as the color pass.
    row = std::max(row, p.anchor_row);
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
    for (i32 iy = h - 1; iy >= 0; --iy) {
        const f32 bottom = v[0].y + static_cast<f32>(iy + 1) * step;
        if (bottom <= row) break;
        const f32 t = (static_cast<f32>(iy) + 0.5f) / static_cast<f32>(h);
        const f32 tex_y = std::lerp(v[0].v, v[2].v, t);
        for (i32 ix = 0; ix < w; ++ix) {
            const f32 tex_x = std::lerp(v[0].u, v[1].u, (static_cast<f32>(ix) + 0.5f) / static_cast<f32>(w));
            if (vram.SampleTexelRgb555(p.tpage, p.clut, p.twin, tex_x, tex_y, p.painted_shadow) != 0u) {
                row = bottom;
                return;
            }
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
    if (!(pitch_rad > 1e-4f)) return {};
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

// Inverts renderer_world_scene.cpp WorldToCameraSpace + ProjectCameraSpacePoint exactly so vertices
// round-trip to (sx, sy, depth_ndc) with 0-pixel error while preserving a horizontal ground plane.
[[nodiscard]] sdk::Float3 UnprojectScreenToWorld(f32 sx, f32 sy, f32 depth_ndc, const CameraFocals& focals,
                                                 const BridgeCameraBasis& basis) noexcept {
    const f32 d = std::clamp(depth_ndc, kMinDepthNdc, kMaxDepthNdc);
    const f32 denom = std::max(1e-4f, 1.0f - (d * ((kCameraFar - kCameraNear) / kCameraFar)));
    const f32 cam_z = std::clamp(kCameraNear / denom, kCameraNear + 1e-3f, kCameraFar - 1.0f);
    const f32 cx = (sx - 0.5f) * cam_z / std::max(1e-5f, focals.half_focal_x);
    const f32 cy = (0.5f - sy) * cam_z / std::max(1e-5f, focals.half_focal_y);
    return {
        basis.eye.x + basis.right.x * cx + basis.up.x * cy + basis.forward.x * cam_z,
        basis.eye.y + basis.right.y * cx + basis.up.y * cy + basis.forward.y * cam_z,
        basis.eye.z + basis.right.z * cx + basis.up.z * cy + basis.forward.z * cam_z,
    };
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
    return {0.75f, 0.55f, 1.0f, 1.0f};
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
    if (pitch_rad > 1e-4f) {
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

[[nodiscard]] sdk::ScissorRect ResolvePrimScissor(const RecordedPrim& prim, i32 base_w, i32 base_h, u32 vw, u32 vh,
                                                  bool wide_viewport, bool widescreen_active, bool force_4x3,
                                                  f32 wide_margin, f32 vis_w, f32 base_hf, f32 sx_4x3_min,
                                                  f32 sx_4x3_max) noexcept {
    const bool full_page_clip =
        prim.clip_x0 <= 0 && prim.clip_x1 >= base_w - 1 && prim.clip_y0 <= 0 && prim.clip_y1 >= base_h - 1;
    if ((prim.viewport_clip || force_4x3) && wide_viewport && full_page_clip) {
        const i32 sx0 = static_cast<i32>(std::floor(sx_4x3_min * static_cast<f32>(vw)));
        const i32 sx1 = static_cast<i32>(std::ceil(sx_4x3_max * static_cast<f32>(vw)));
        return {std::clamp<i32>(sx0, 0, static_cast<i32>(vw)), 0,
                std::max<i32>(0, std::min<i32>(sx1, static_cast<i32>(vw)) - sx0), static_cast<i32>(vh), true};
    }
    if (full_page_clip) return {};
    const bool full_width = widescreen_active && !prim.viewport_clip && prim.clip_x0 <= 0 && prim.clip_x1 >= base_w - 1;
    const f32 nx0 = full_width ? 0.0f : std::clamp((static_cast<f32>(prim.clip_x0) + wide_margin) / vis_w, 0.0f, 1.0f);
    const f32 ny0 = std::clamp(static_cast<f32>(prim.clip_y0) / base_hf, 0.0f, 1.0f);
    const f32 nx1 =
        full_width ? 1.0f : std::clamp((static_cast<f32>(prim.clip_x1 + 1) + wide_margin) / vis_w, 0.0f, 1.0f);
    const f32 ny1 = std::clamp(static_cast<f32>(prim.clip_y1 + 1) / base_hf, 0.0f, 1.0f);
    const i32 px0 = static_cast<i32>(std::floor(nx0 * static_cast<f32>(vw)));
    const i32 py0 = static_cast<i32>(std::floor(ny0 * static_cast<f32>(vh)));
    const i32 px1 = static_cast<i32>(std::ceil(nx1 * static_cast<f32>(vw)));
    const i32 py1 = static_cast<i32>(std::ceil(ny1 * static_cast<f32>(vh)));
    return {px0, py0, std::max<i32>(0, px1 - px0), std::max<i32>(0, py1 - py0), true};
}

[[nodiscard]] sdk::DrawMeta BuildPrimDrawMeta(const RecordedPrim& prim, u32 layer, u32 abr, bool ui_bucket,
                                              bool is_actor, bool is_additive_effect, bool widescreen_active,
                                              f32 min_lx, f32 max_lx, f32 base_wf) noexcept {
    sdk::DrawMeta meta{};
    meta.struct_size = static_cast<u32>(sizeof(sdk::DrawMeta));
    const u64 fallback_id = ::core::Fnv1a64MixU64(
        ::core::Fnv1a64MixU64(::core::Fnv1a64MixU64(static_cast<u64>(layer), static_cast<u64>(prim.bucket)),
                              (static_cast<u64>(prim.tpage) << 16u) | static_cast<u64>(prim.clut)),
        static_cast<u64>(prim.owner_raised ? 1u : 0u));
    meta.draw_id =
        kDynamicMeshDrawIdTag | ((prim.owner_name != 0u ? prim.owner_name : fallback_id) & kDrawIdPayloadMask);
    meta.reserved = static_cast<u16>(prim.battle_role & 3u);
    meta.support_y = prim.support_y;

    if (ui_bucket) {
        meta.render_class = static_cast<u8>(sdk::RenderClass::UI);
        meta.flags = sdk::kDrawMetaFlagNoBloom;
    } else if (prim.bucket == psx::DrawBucket::Effect || prim.bucket == psx::DrawBucket::EffectFront ||
               (prim.semi && (abr == 1u || abr == 2u))) {
        meta.render_class = static_cast<u8>(sdk::RenderClass::Effect);
        meta.flags = is_additive_effect ? sdk::kDrawMetaFlagNone : sdk::kDrawMetaFlagNoBloom;
    } else if (is_actor) {
        meta.render_class = static_cast<u8>(sdk::RenderClass::Actor);
        meta.flags = sdk::kDrawMetaFlagGrounded | sdk::kDrawMetaFlagNoBloom;
    } else if (prim.owner_raised) {
        meta.render_class = static_cast<u8>(sdk::RenderClass::RaisedProp);
        meta.flags = sdk::kDrawMetaFlagOccluder | sdk::kDrawMetaFlagNoBloom;
    } else if (prim.is_scrolling_decal) {
        meta.render_class = static_cast<u8>(sdk::RenderClass::Water);
        meta.flags = sdk::kDrawMetaFlagNoBloom;
    } else {
        meta.render_class = static_cast<u8>(sdk::RenderClass::Terrain);
        meta.flags = sdk::kDrawMetaFlagNoBloom;
    }
    if (widescreen_active && !ui_bucket && (min_lx < 0.0f || max_lx > base_wf)) {
        meta.flags = static_cast<u8>(meta.flags | contract::kDrawMetaFlagWidescreenStaged);
    }
    return meta;
}

struct SpellEmitContext {
    const DisplayPageBuffer& page;
    const FieldEnvironment& fe;
    f32 vwf = 1280.0f;
    f32 vhf = 720.0f;
    f32 wide_margin = 0.0f;
    f32 vis_w = 320.0f;
    f32 base_h = 240.0f;
    u64 frame_counter = 0u;
};

void EmitActiveSpellEffects(const SpellEmitContext& sctx, std::vector<sdk::LocalLight>& out_lights,
                            std::vector<sdk::VfxCue>& out_cues, u64& last_cue_frame, u16& last_cue_ability) {
    const FieldEnvironment& fe = sctx.fe;
    const bool has_ability = fe.active_ability_id > 0u && fe.active_ability_id < kRetailAbilityCount;
    const SpellVisualRecipe recipe = ResolveSpellVisualRecipe(fe.active_ability_id);
    if (has_ability && recipe.motif_id == kReservedSpellMotif) return;

    const bool has_target = (fe.battle_visual_flags & SceneBattleVisTargetActor) != 0u;
    const f32 caster_lx = static_cast<f32>(fe.active_actor_x);
    const f32 caster_ly = static_cast<f32>(fe.active_actor_y);
    const f32 target_lx = has_target ? static_cast<f32>(fe.target_actor_x) : caster_lx;
    const f32 target_ly = has_target ? static_cast<f32>(fe.target_actor_y) : caster_ly;
    const LiveEffectCentroid live_fx =
        MeasureLiveBattleEffectCentroid(sctx.page, -sctx.wide_margin, sctx.vis_w - sctx.wide_margin, 0.0f, sctx.base_h);
    const f32 head_lx = live_fx.valid ? live_fx.x : target_lx;
    const f32 head_ly = live_fx.valid ? live_fx.y : target_ly;
    const auto map_px = [&](f32 lx, f32 ly) noexcept -> sdk::Float2 {
        return {std::clamp((lx + sctx.wide_margin) / sctx.vis_w, 0.0f, 1.0f) * sctx.vwf,
                std::clamp(ly / sctx.base_h, 0.0f, 1.0f) * sctx.vhf};
    };
    const auto head_px = map_px(head_lx, head_ly);
    const auto target_px = map_px(target_lx, target_ly);

    const sdk::ColorRGBA col = has_ability ? recipe.color : ElementLightColor(fe.active_element_mask);
    const bool focused = fe.active_element_mask == 0u || (fe.active_element_mask & (0x04u | 0x20u)) != 0u;
    const f32 radius_vh = has_ability ? recipe.radius_vh : (focused ? 0.24f : 0.28f);
    const f32 intensity = has_ability ? recipe.intensity : 0.92f;
    const u32 light_flags = (!has_ability || recipe.casts_shadow) ? kLocalLightFlagCastsShadow : 0u;

    if (radius_vh > 0.0f && intensity > 0.0f) {
        out_lights.push_back({head_px.x, head_px.y, 0.25f, radius_vh * sctx.vhf, col.r, col.g, col.b, intensity,
                              sdk::kLightPrioritySecondaryAccent, light_flags});
        if (fe.active_ability_id == 150u && has_target && live_fx.valid) {
            out_lights.push_back({target_px.x, target_px.y, 0.25f, (radius_vh * 0.85f) * sctx.vhf, col.r, col.g, col.b,
                                  intensity * 0.78f, sdk::kLightPrioritySecondaryAccent, light_flags});
        } else if (fe.active_ability_id == 105u && live_fx.valid) {
            out_lights.push_back({head_px.x, head_px.y, 0.25f, (radius_vh * 1.25f) * sctx.vhf, 0.58f, 0.86f, 1.00f,
                                  intensity * 0.34f, sdk::kLightPrioritySecondaryAccent, 0u});
        }
    }

    constexpr u64 kSpellCueCadenceFrames = 4u;
    const bool new_cast = (fe.active_ability_id != last_cue_ability) || (sctx.frame_counter < last_cue_frame) ||
                          ((sctx.frame_counter - last_cue_frame) >= kSpellCueCadenceFrames);
    if (!has_ability || recipe.motif_id == kReservedSpellMotif || !new_cast) return;
    last_cue_ability = fe.active_ability_id;
    last_cue_frame = sctx.frame_counter;
    const f32 head_nx = std::clamp((head_lx + sctx.wide_margin) / sctx.vis_w, 0.0f, 1.0f);
    const f32 head_ny = std::clamp(head_ly / sctx.base_h, 0.0f, 1.0f);
    const f32 orig_nx = std::clamp((caster_lx + sctx.wide_margin) / sctx.vis_w, 0.0f, 1.0f);
    const f32 orig_ny = std::clamp(caster_ly / sctx.base_h, 0.0f, 1.0f);
    const u32 cue_flags = (static_cast<u32>(recipe.level) & 0x03u) |
                          (recipe.has_trajectory ? kVfxCueFlagHasTrajectory : 0u) | kVfxCueFlagNormalizedCoords;
    out_cues.push_back(sdk::VfxCue{
        .kind = kVfxCueKindCombat,
        .motif_id = recipe.motif_id,
        .x = head_nx,
        .y = head_ny,
        .z = live_fx.valid ? live_fx.view_z : fe.target_actor_view_z,
        .target_x = recipe.has_trajectory ? orig_nx : 0.0f,
        .target_y = recipe.has_trajectory ? orig_ny : 0.0f,
        .target_z = fe.active_actor_view_z,
        .intensity = std::clamp(intensity, 0.35f, 1.45f),
        .scale = 1.0f,
        .flags = cue_flags,
    });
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
    if (!(p.owner_anchored || p.owner_sprite || p.battle_role != 0u)) return;
    if (p.bucket == psx::DrawBucket::Effect || p.bucket == psx::DrawBucket::EffectFront) return;
    auto [sit, sinserted] = support_view_z.try_emplace(shadow_owner, prim_vz);
    if (!sinserted) sit->second = std::max(sit->second, prim_vz);
}

void AppendComposedPartQuad(std::vector<sdk::MeshVertex>& out_verts, std::vector<u32>& out_indices, u32 local_base,
                            f32 x0, f32 y0, f32 x1, f32 y1, f32 u0, f32 v0, f32 u1, f32 v1, f32 d_ndc,
                            const sdk::ColorRGBA& col, f32 wide_margin, f32 vis_w, f32 base_hf,
                            const CameraFocals& focals, const BridgeCameraBasis& basis) {
    const sdk::Float3 n{0.0f, 0.35f, 0.94f};
    const std::array<std::pair<sdk::Float2, sdk::Float2>, 4u> corners{{
        {{x0, y0}, {u0, v0}},
        {{x1, y0}, {u1, v0}},
        {{x0, y1}, {u0, v1}},
        {{x1, y1}, {u1, v1}},
    }};
    for (const auto& [xy, uv] : corners) {
        out_verts.push_back(
            {UnprojectScreenToWorld((xy.x + wide_margin) / vis_w, xy.y / base_hf, d_ndc, focals, basis), uv, col, n});
    }
    out_indices.insert(out_indices.end(), {local_base, local_base + 1u, local_base + 2u, local_base + 2u,
                                           local_base + 1u, local_base + 3u});
}

} // namespace

AuraAction ResolveAuraAction(u16 ability_id) noexcept {
    constexpr u16 kKyrie = 105u;
    constexpr u16 kEnemyKyrie = 207u;
    constexpr u16 kRestoreForm = 217u;
    if (ability_id == kKyrie || ability_id == kEnemyKyrie) return AuraAction::Kyrie;
    if (ability_id == kRestoreForm) return AuraAction::Restore;
    const auto recipe = ResolveSpellVisualRecipe(ability_id);
    return recipe.motif_id == kReservedSpellMotif ? AuraAction::None : recipe.action;
}

SceneEmitter::SceneEmitter() {
    m_owner_view_z.reserve(64u);
    m_support_view_z.reserve(64u);
    m_flush_vertices.reserve(32768u);
    m_flush_indices.reserve(49152u);
    m_flush_slices.reserve(1024u);
    m_flush_meshes.reserve(1024u);
    m_flush_meta.reserve(1024u);
    m_flush_sprites.reserve(16u);
    m_flush_lights.reserve(16u);
    m_flush_casters.reserve(16u);
    m_flush_cues.reserve(16u);
}

void SceneEmitter::PushVisualDiagBindings(const sdk::HostServiceTable& services,
                                          const EnhancementPolicy& policy) noexcept {
    if (!m_diag_dirty || !policy.rmlui_overlay || !sdk::SupportsUI(&services) || services.ui->set_value == nullptr) {
        return;
    }
    const auto set_b = [&](const char* k, bool v) noexcept {
        const sdk::UIValue val{contract::kUIBool, v, 0, 0.0, nullptr};
        (void)services.ui->set_value(services.host, k, &val);
    };
    const auto set_i = [&](const char* k, i64 v) noexcept {
        const sdk::UIValue val{contract::kUIInt, false, v, 0.0, nullptr};
        (void)services.ui->set_value(services.host, k, &val);
    };
    set_i("video.occlusion_reveal", static_cast<i64>(std::min<u8>(m_diag.occlusion_mode, 7u)));
    set_i("video.occlusion_reveal_strength",
          static_cast<i64>(std::lround(std::clamp(m_diag.occlusion_strength, 0.0f, 1.0f) * 100.0f)));
    set_i("video.occlusion_reveal_softness",
          static_cast<i64>(std::lround(std::clamp(m_diag.occlusion_softness, 0.0f, 1.0f) * 100.0f)));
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

void SceneEmitter::SubmitEnvironmentAndAux(const sdk::HostServiceTable& services, const DisplayPageBuffer& page,
                                           const FieldEnvironment& last_field_env, u32 viewport_w, u32 viewport_h,
                                           const EnhancementPolicy& policy, bool widescreen_active, f32 wide_margin,
                                           f32 vis_w, f32 base_h, u64 warp_epoch, u64 frame_counter) {
    const FieldEnvironment& fe = page.has_field_env ? page.field_env : last_field_env;
    const f32 vwf = static_cast<f32>(viewport_w);
    const f32 vhf = static_cast<f32>(viewport_h);

    sdk::SceneEnvironment env = MakeNeutralEnv(page.clear_color);
    env.sun_direction = {0.35f, 0.85f, 0.40f};
    env.sun_color = {1.0f, 0.96f, 0.88f, 1.0f};
    env.time_of_day = 12.0f;
    env.widescreen_mode = (policy.widescreen && widescreen_active) ? 1u : 0u;
    env.warp_epoch = warp_epoch;

    m_flush_lights.clear();
    m_flush_casters.clear();
    m_flush_cues.clear();
    PushVisualDiagBindings(services, policy);

    if (policy.hd_lighting && !policy.IsVanilla() && page.has_field_env && fe.region != SceneDefault) {
        env.hd_lighting = m_diag.lighting_enabled;
        env.tonemap = sdk::kTonemapPbrNeutral;
        env.interior = !psx::ReceivesSunlight(fe.region);
        if ((fe.flags & SceneEnvFlagHasClock) != 0u) {
            env.time_of_day = std::fmod(static_cast<f32>(fe.clock_tick) * 24.0f / 86400.0f, 24.0f);
        }
        const f32 sun_yaw = std::isfinite(fe.cam_yaw) ? fe.cam_yaw : 0.6f;
        const bool is_battle_region = (fe.region == SceneBattle || fe.region == SceneOutdoorBattle);
        // In battle arenas keep sun_z >= 0.22 so directional CSM shadows project onto the arena floor
        // beneath/behind bosses and actors instead of casting forward onto foreground scrap.
        const f32 sun_z =
            is_battle_region ? std::max(0.22f, std::abs(std::sin(sun_yaw)) * 0.42f) : (std::sin(sun_yaw) * 0.48f);
        env.sun_direction = {std::cos(sun_yaw) * 0.48f, 0.82f, sun_z};

        const bool auto_fishing = (fe.region == SceneWater && fe.area_id == 0u && fe.light_atlas == SceneAtlasCommon &&
                                   fe.combatant_count == 0u);
        const bool paused_menu = (fe.flags & SceneEnvFlagPaused) != 0u;
        const bool spell_active = (fe.battle_visual_flags & SceneBattleVisSpellActive) != 0u;

        // PresentationPhase: Overworld=0, Field=1, Battle=2, Casting=3, Camp=4, Menu=5, Fishing=8.
        struct RegionProfile {
            sdk::ColorRGBA ambient;
            sdk::ColorRGBA sun;
            u8 phase;
        };
        // Strictly white-balanced neutral ambient/sun tints (<= 0.04 channel deviation from 1.0)
        // calibrated for the 0.72/0.28 convex partition and uninflated Khronos PBR Neutral.
        static constexpr std::array<RegionProfile, 11u> kRegionProfiles{{
            {{1.00f, 1.00f, 1.00f, 1.0f}, {1.00f, 1.00f, 1.00f, 1.00f}, 1u},
            {{0.99f, 1.00f, 1.02f, 1.0f}, {0.99f, 1.00f, 1.02f, 1.00f}, 1u},
            {{1.00f, 1.01f, 0.99f, 1.0f}, {1.02f, 1.01f, 0.98f, 1.00f}, 1u},
            {{1.00f, 1.00f, 1.00f, 1.0f}, {1.01f, 1.00f, 0.99f, 1.00f}, 1u},
            {{1.02f, 0.99f, 0.97f, 1.0f}, {1.03f, 0.99f, 0.96f, 1.00f}, 4u},
            {{0.99f, 1.01f, 1.02f, 1.0f}, {1.00f, 1.00f, 1.01f, 1.00f}, 1u},
            {{1.02f, 1.00f, 0.98f, 1.0f}, {1.02f, 1.00f, 0.97f, 1.00f}, 1u},
            {{1.00f, 1.00f, 1.00f, 1.0f}, {1.00f, 1.00f, 1.00f, 1.00f}, 2u},
            {{1.00f, 1.00f, 1.00f, 1.0f}, {1.01f, 1.00f, 0.99f, 1.00f}, 0u},
            {{1.00f, 1.00f, 1.00f, 1.0f}, {1.01f, 1.00f, 0.99f, 1.00f}, 1u},
            {{1.00f, 1.00f, 1.00f, 1.0f}, {1.01f, 1.00f, 0.99f, 1.00f}, 2u},
        }};
        const RegionProfile& rp =
            kRegionProfiles[static_cast<usize>(fe.region) < kRegionProfiles.size() ? static_cast<usize>(fe.region)
                                                                                   : 0u];
        env.ambient_color = rp.ambient;
        env.sun_color = rp.sun;
        env.presentation_phase =
            (fe.region == SceneWater && auto_fishing) ? 8u : ((rp.phase == 2u && spell_active) ? 3u : rp.phase);
        if (fe.region == SceneDesert) {
            env.weather_kind = 5u;
            env.weather_intensity = (m_diag.wind_mode == WindMode::Off) ? 0.0f : 0.30f;
        }
        if (paused_menu) env.presentation_phase = 5u;
        if (m_phase_override != kAutoPresentationPhase) env.presentation_phase = m_phase_override;

        const bool is_fishing = (env.presentation_phase == 8u);
        if (!env.interior && !paused_menu && !is_fishing && env.weather_kind == 0u) {
            env.weather_intensity =
                (m_diag.wind_mode == WindMode::On) ? 0.24f : (m_diag.wind_mode == WindMode::Reduced ? 0.12f : 0.0f);
        }

        if (m_diag.lighting_enabled && !is_fishing && spell_active && (fe.flags & SceneEnvFlagNoEffectLight) == 0u) {
            const SpellEmitContext sctx{page, fe, vwf, vhf, wide_margin, vis_w, base_h, frame_counter};
            EmitActiveSpellEffects(sctx, m_flush_lights, m_flush_cues, m_last_spell_cue_frame,
                                   m_last_spell_cue_ability);
        }
    }

    if (services.render->set_environment != nullptr) (void)services.render->set_environment(services.host, &env);
    (void)sdk::SubmitLocalLights(&services, m_flush_lights);
    (void)sdk::SubmitShadowCasters(&services, m_flush_casters);
    const bool emit_auras = policy.hd_lighting && !policy.IsVanilla() && m_diag.lighting_enabled &&
                            page.has_field_env && fe.region != SceneDefault && fe.region != SceneWater &&
                            (fe.flags & SceneEnvFlagPaused) == 0u;
    if (emit_auras && page.aura_count != 0u) {
        SubmitAuraPage(services, page, wide_margin, vis_w, base_h);
    }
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
        support.tick = tick;
        support.offset = support.row - support.origin;
        if (const auto prev = m_last_support.find(id); prev != m_last_support.end() &&
                                                       support.tick >= prev->second.tick && support.origin != 0.0f &&
                                                       std::abs(support.offset - prev->second.offset) < kPoseCutRows) {
            const auto dt = static_cast<f32>(support.tick - prev->second.tick);
            support.offset = std::lerp(prev->second.offset, support.offset, 1.0f - std::exp(-dt / kTrimTauFrames));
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

void SceneEmitter::FlushToEngine(const sdk::HostServiceTable& services, VramTextureCache& vram,
                                 const EmitFrameContext& ctx) {
    if (!sdk::SupportsRender(&services)) return;
    const u32 vw = ctx.viewport_w > 0u ? ctx.viewport_w : 1280u;
    const u32 vh = ctx.viewport_h > 0u ? ctx.viewport_h : 720u;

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

    const i32 base_w = ctx.gpu.disp_w > 0 ? ctx.gpu.disp_w : psx::kRetailViewportWidth;
    const i32 base_h = ctx.gpu.disp_h > 0 ? ctx.gpu.disp_h : psx::GPURegisters::kDefaultHeight;
    const f32 base_wf = static_cast<f32>(base_w);
    const f32 base_hf = static_cast<f32>(base_h);
    const EnhancementPolicy eff_policy = m_diag.vanilla ? kVanillaPolicy : ctx.policy;
    const bool force_4x3 =
        !eff_policy.widescreen || (page.has_field_env && (page.field_env.flags & SceneEnvFlagStandard4x3Scene) != 0u);
    const f32 host_aspect = static_cast<f32>(vw) / static_cast<f32>(vh);
    const bool wide_viewport = eff_policy.widescreen && host_aspect > (kStandard4x3Aspect * kWidescreenDeadzone);
    const bool widescreen_active = !force_4x3 && wide_viewport;
    const f32 effective_aspect = wide_viewport ? host_aspect : kStandard4x3Aspect;
    const f32 vis_w = wide_viewport ? (base_hf * effective_aspect) : base_wf;
    const f32 wide_margin = wide_viewport ? (0.5f * (vis_w - base_wf)) : 0.0f;

    if (page.has_field_env &&
        (page.field_env.area_id != ctx.last_area_id || page.field_env.region != ctx.last_region)) {
        ctx.last_area_id = page.field_env.area_id;
        ctx.last_region = page.field_env.region;
        ++ctx.warp_epoch;
        ++ctx.camera_cut_epoch;
    }

    const f32 bridge_pitch = ResolveBridgeCameraPitch(eff_policy, page);
    const BridgeCameraBasis cam_basis = BuildBridgeCameraBasis(bridge_pitch);
    const sdk::CameraView cam = MakeScreenCamera(ctx.camera_cut_epoch, wide_viewport, bridge_pitch);
    if (services.render->set_camera != nullptr) (void)services.render->set_camera(services.host, &cam);
    vram.EnsureWhiteTexture(services);

    const i32 bg_src_x = page.prims.empty() ? ctx.gpu.disp_x : 0;
    const i32 bg_src_y = page.prims.empty() ? ctx.gpu.disp_y : page.origin_y;
    if ((page.has_direct_vram_bg || page.prims.empty()) &&
        vram.UploadDisplayTexture(services, false, bg_src_x, bg_src_y, base_w, base_h)) {
        const u32 bg_layer = (page.prims.empty() && !page.has_field_env) ? kLayerGameUi : 0u;
        m_flush_sprites.push_back(
            MakeScreenQuadSprite(wide_margin / vis_w, base_wf / vis_w, kDisplayVramTextureId, bg_layer));
    }

    const CameraFocals focals = ComputeCameraHalfFocals(kCameraFocal, effective_aspect);
    const f32 sx_4x3_min = wide_margin / vis_w;
    const f32 sx_4x3_max = (base_wf + wide_margin) / vis_w;
    const usize prim_total = page.prims.size();

    BuildOwnerSupports(vram, ctx, eff_policy.hd_lighting);

    const SpriteCompositionRegistry* active_comp_reg =
        (eff_policy.sprite_composition && m_diag.sprite_extensions_enabled)
            ? (m_sprite_registry != nullptr ? m_sprite_registry : &ActiveSpriteCompositionRegistry())
            : nullptr;
    const bool compose_sprites =
        active_comp_reg != nullptr && active_comp_reg->IsEnabled() && active_comp_reg->RuleCount() > 0u;

    const auto ensure_slice = [&](u32 layer, u64 tex_id, u8 blend, bool semi_flag, u8 abr_mode,
                                  const sdk::ScissorRect& scissor, const sdk::DrawMeta& meta) -> MeshBatchSlice& {
        const bool can_merge = !m_flush_slices.empty() && m_flush_slices.back().proto.layer == layer &&
                               m_flush_slices.back().proto.texture_id == tex_id &&
                               m_flush_slices.back().proto.blend == blend &&
                               m_flush_slices.back().proto.semi_transparent == semi_flag &&
                               m_flush_slices.back().proto.abr_mode == abr_mode &&
                               SameScissor(m_flush_slices.back().proto.scissor, scissor) &&
                               SameMetaClass(m_flush_slices.back().meta, meta);
        if (!can_merge) {
            m_flush_slices.push_back(MeshBatchSlice{
                .vertex_offset = m_flush_vertices.size(),
                .index_offset = m_flush_indices.size(),
                .proto = sdk::MeshDraw{.texture_id = tex_id,
                                       .layer = layer,
                                       .blend = blend,
                                       .depth_write =
                                           WritesSceneDepth(layer, blend, semi_flag, meta, eff_policy.hd_lighting),
                                       .abr_mode = abr_mode,
                                       .semi_transparent = semi_flag,
                                       .scissor = scissor},
                .meta = meta,
            });
        }
        return m_flush_slices.back();
    };

    const auto append_prim_pass = [&](const RecordedPrim& prim, u64 tex_id, u8 blend, bool semi_flag, u8 abr_mode,
                                      f32 alpha_val, u32 layer, const sdk::ScissorRect& scissor,
                                      const sdk::DrawMeta& meta, f32 fallback_depth, bool expand_wide_fade) {
        auto& slice = ensure_slice(layer, tex_id, blend, semi_flag, abr_mode, scissor, meta);
        const u32 local_base = static_cast<u32>(m_flush_vertices.size() - slice.vertex_offset);
        const sdk::Float3 normal = (meta.render_class == static_cast<u8>(sdk::RenderClass::Actor))
                                       ? sdk::Float3{0.0f, 0.35f, 0.94f}
                                       : sdk::Float3{0.0f, 1.0f, 0.0f};

        for (u8 i = 0u; i < prim.vertex_count; ++i) {
            const RecordedVertex& rv = page.vertices[static_cast<usize>(prim.first_vertex) + i];
            f32 sx = (rv.x + wide_margin) / vis_w;
            if (expand_wide_fade) {
                if (rv.x <= 1.0f)
                    sx = 0.0f;
                else if (rv.x >= base_wf - 1.0f)
                    sx = 1.0f;
            }
            const f32 eff_vz = ((meta.flags & contract::kDrawMetaFlagScreenSupport) != 0u &&
                                meta.render_class == static_cast<u8>(sdk::RenderClass::Actor))
                                   ? SupportDepth(ShadowOwner(prim), prim.owner_name, rv.view_z)
                                   : OwnerDepth(prim.owner_name, rv.view_z);
            const sdk::Float3 world_pos = UnprojectScreenToWorld(
                sx, rv.y / base_hf, MapViewZToDepthNdc(eff_vz, fallback_depth), focals, cam_basis);
            const f32 inv_col = prim.textured ? (1.0f / 128.0f) : (1.0f / 255.0f);
            const sdk::ColorRGBA col =
                (prim.textured && prim.raw_tex)
                    ? sdk::ColorRGBA{1.0f, 1.0f, 1.0f, alpha_val}
                    : sdk::ColorRGBA{static_cast<f32>(rv.r) * inv_col, static_cast<f32>(rv.g) * inv_col,
                                     static_cast<f32>(rv.b) * inv_col, alpha_val};
            const sdk::Float2 uv =
                prim.textured ? sdk::Float2{rv.u * kInvPageDim, rv.v * kInvPageDim} : sdk::Float2{0.5f, 0.5f};
            m_flush_vertices.push_back(sdk::MeshVertex{world_pos, uv, col, normal});
        }

        if (prim.vertex_count == 3u) {
            m_flush_indices.insert(m_flush_indices.end(), {local_base, local_base + 1u, local_base + 2u});
            slice.index_count += 3u;
        } else {
            m_flush_indices.insert(m_flush_indices.end(), {local_base, local_base + 1u, local_base + 2u,
                                                           local_base + 2u, local_base + 1u, local_base + 3u});
            slice.index_count += 6u;
        }
        slice.vertex_count += prim.vertex_count;
    };

    const u32 replaced_ui_mask = (eff_policy.rmlui_overlay && engine_supports_replaced_ui_screens(&services))
                                     ? services.ui->get_replaced_ui_screens_mask(services.host)
                                     : 0u;
    const bool suppress_native_ui =
        eff_policy.rmlui_overlay && HookSystem::ShouldSuppressNativeUiLayer(replaced_ui_mask);

    for (usize pi = 0u; pi < prim_total; ++pi) {
        const RecordedPrim& prim = page.prims[pi];
        if (prim.vertex_count < 3u || prim.vertex_count > 4u ||
            static_cast<usize>(prim.first_vertex) + prim.vertex_count > page.vertices.size()) {
            continue;
        }

        if (suppress_native_ui &&
            (prim.bucket == psx::DrawBucket::GameUI || (prim.bucket == psx::DrawBucket::TopFade && prim.textured) ||
             (prim.bucket == psx::DrawBucket::Unknown && prim.scene_layer == psx::SceneLayer::Overlay))) {
            continue;
        }

        const u32 layer = LayerForPrimitive(prim.bucket, prim.scene_layer);
        const bool ui_bucket = layer >= kLayerInactive;
        const u32 abr = (static_cast<u32>(prim.tpage) >> 5u) & 3u;
        const bool is_actor = prim.owner_anchored || prim.owner_sprite || prim.battle_role != 0u;
        const bool is_additive_effect = !ui_bucket && prim.semi && abr == 1u;

        f32 min_lx = page.vertices[prim.first_vertex].x, max_lx = min_lx;
        f32 min_ly = page.vertices[prim.first_vertex].y, max_ly = min_ly;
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

        const bool expand_wide_fade =
            widescreen_active && !prim.textured && !prim.viewport_clip &&
            (prim.bucket == psx::DrawBucket::TopFade || prim.bucket == psx::DrawBucket::Backdrop ||
             prim.bucket == psx::DrawBucket::EffectFront || prim.bucket == psx::DrawBucket::Effect) &&
            min_lx <= 1.0f && max_lx >= base_wf - 1.0f && min_ly <= 1.0f && max_ly >= base_hf - 1.0f;
        const sdk::ScissorRect scissor =
            ResolvePrimScissor(prim, base_w, base_h, vw, vh, wide_viewport, widescreen_active, force_4x3, wide_margin,
                               vis_w, base_hf, sx_4x3_min, sx_4x3_max);
        const f32 fallback_depth =
            0.90f - ((prim_total > 1u ? static_cast<f32>(pi) / static_cast<f32>(prim_total - 1u) : 0.0f) * 0.80f);

        sdk::DrawMeta meta = BuildPrimDrawMeta(prim, layer, abr, ui_bucket, is_actor, is_additive_effect,
                                               widescreen_active, min_lx, max_lx, base_wf);
        if (eff_policy.hd_lighting) SetShadowMeta(meta, prim, base_hf);
        const psx::HiddenSlots hidden = eff_policy.hd_lighting ? prim.painted_shadow : psx::HiddenSlots{};

        bool has_composed = false;
        if (compose_sprites && is_actor && prim.textured && !ui_bucket && prim.vertex_count == 4u &&
            prim.sprite_meta_idx < page.sprite_metas.size()) {
            const auto& sm = page.sprite_metas[prim.sprite_meta_idx];
            const auto& v0 = page.vertices[prim.first_vertex];
            const auto& v1 = page.vertices[prim.first_vertex + 1u];
            const auto& v2 = page.vertices[prim.first_vertex + 2u];
            const f32 tr = prim.raw_tex ? 1.0f : (static_cast<f32>(v0.r) / 128.0f);
            const f32 tg = prim.raw_tex ? 1.0f : (static_cast<f32>(v0.g) / 128.0f);
            const f32 tb = prim.raw_tex ? 1.0f : (static_cast<f32>(v0.b) / 128.0f);
            const f32 owner_vz = OwnerDepth(prim.owner_name, avg_vz);
            const SpriteComposeContext comp_ctx{
                .state = sm.state,
                .owner_name = prim.owner_name,
                .tpage = prim.tpage,
                .clut = prim.clut,
                .parent_w = static_cast<i16>(std::lround(std::max(1.0f, max_lx - min_lx))),
                .parent_h = static_cast<i16>(std::lround(std::max(1.0f, max_ly - min_ly))),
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
                    .fade_alpha = prim.semi ? SemiAbrEffectiveAlpha(abr) : 1.0f,
                    .view_z = owner_vz,
                    .support_y = prim.support_y,
                    .battle_role = prim.battle_role,
                    .flipped_x = (v1.u < v0.u),
                    .flipped_y = (v2.v < v0.v),
                    .painted_shadow = hidden,
                }};
            active_comp_reg->Resolve(comp_ctx, m_resolved_comp);
            has_composed = !m_resolved_comp.parts.empty() || m_resolved_comp.suppress_parent;
        }

        const auto emit_composed_parts = [&](psx::SpriteLayer target_layer) {
            if (!has_composed) return;
            for (const ComposedSpritePart& part : m_resolved_comp.parts) {
                if (part.layer != target_layer || part.w == 0u || part.h == 0u) continue;
                const auto slot = vram.ResolveTexture(services, part.tpage, part.clut, prim.twin,
                                                      StpMaskMode::AllOpaque, part.painted_shadow, ctx.frame_counter);
                if (!slot.has_value()) continue;
                auto part_meta = meta;
                if ((part.inherit_flags & kSpriteInheritShadow) == 0u) {
                    part_meta.flags &=
                        static_cast<u8>(~(contract::kDrawMetaFlagScreenSupport | sdk::kDrawMetaFlagGrounded));
                }
                auto& s = ensure_slice(layer, slot->tex_id, sdk::kBlendAlpha, false, 0u, scissor, part_meta);
                const u32 lb = static_cast<u32>(m_flush_vertices.size() - s.vertex_offset);
                const f32 x0 = min_lx + part.draw_x, y0 = min_ly + part.draw_y;
                const f32 x1 = x0 + static_cast<f32>(part.w), y1 = y0 + static_cast<f32>(part.h);
                const f32 u0 = static_cast<f32>(part.flipped_x ? (part.u + part.w) : part.u) * kInvPageDim;
                const f32 u1 = static_cast<f32>(part.flipped_x ? part.u : (part.u + part.w)) * kInvPageDim;
                const f32 v0 = static_cast<f32>(part.flipped_y ? (part.v + part.h) : part.v) * kInvPageDim;
                const f32 v1 = static_cast<f32>(part.flipped_y ? part.v : (part.v + part.h)) * kInvPageDim;
                const f32 fl = std::clamp(part.hit_flash, 0.0f, 1.0f);
                const sdk::ColorRGBA c{part.tint_r + (1.0f - part.tint_r) * fl, part.tint_g + (1.0f - part.tint_g) * fl,
                                       part.tint_b + (1.0f - part.tint_b) * fl, std::clamp(part.alpha, 0.0f, 1.0f)};
                const f32 d_ndc =
                    std::clamp(MapViewZToDepthNdc(part.view_z, fallback_depth) - static_cast<f32>(part.z_bias) * 1e-4f,
                               kMinDepthNdc, kMaxDepthNdc);
                AppendComposedPartQuad(m_flush_vertices, m_flush_indices, lb, x0, y0, x1, y1, u0, v0, u1, v1, d_ndc, c,
                                       wide_margin, vis_w, base_hf, focals, cam_basis);
                s.vertex_count += 4u;
                s.index_count += 6u;
            }
        };

        emit_composed_parts(psx::SpriteLayer::Behind);
        if (!(has_composed && m_resolved_comp.suppress_parent)) {
            if (!prim.textured) {
                append_prim_pass(prim, kWhiteTextureId, prim.semi ? MapAbrToBlend(abr) : sdk::kBlendAlpha, prim.semi,
                                 static_cast<u8>(abr), prim.semi ? SemiVertexAlpha(abr) : 1.0f, layer, scissor, meta,
                                 fallback_depth, expand_wide_fade);
            } else if (!prim.semi) {
                if (const auto slot = vram.ResolveTexture(services, prim.tpage, prim.clut, prim.twin,
                                                          StpMaskMode::AllOpaque, hidden, ctx.frame_counter);
                    slot.has_value()) {
                    append_prim_pass(prim, slot->tex_id, sdk::kBlendAlpha, false, 0u, 1.0f, layer, scissor, meta,
                                     fallback_depth, false);
                }
            } else if (const auto stp1 = vram.ResolveTexture(services, prim.tpage, prim.clut, prim.twin,
                                                             StpMaskMode::Stp1Only, hidden, ctx.frame_counter);
                       stp1.has_value()) {
                if (stp1->has_stp0) {
                    if (const auto stp0 = vram.ResolveTexture(services, prim.tpage, prim.clut, prim.twin,
                                                              StpMaskMode::Stp0Only, hidden, ctx.frame_counter);
                        stp0.has_value()) {
                        append_prim_pass(prim, stp0->tex_id, sdk::kBlendAlpha, false, 0u, 1.0f, layer, scissor, meta,
                                         fallback_depth, false);
                    }
                }
                if (stp1->has_stp1) {
                    append_prim_pass(prim, stp1->tex_id, MapAbrToBlend(abr), true, static_cast<u8>(abr),
                                     SemiVertexAlpha(abr), layer, scissor, meta, fallback_depth, false);
                }
            }
        }
        emit_composed_parts(psx::SpriteLayer::Replace);
        emit_composed_parts(psx::SpriteLayer::Front);
        emit_composed_parts(psx::SpriteLayer::Overlay);
    }

    SubmitEnvironmentAndAux(services, page, ctx.last_field_env, vw, vh, eff_policy, widescreen_active, wide_margin,
                            vis_w, base_hf, ctx.warp_epoch, ctx.frame_counter);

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
    SubmitLists(services, page.clear_color);
    ctx.last_primitive_count = prim_total;
}

} // namespace bof3::bridge
