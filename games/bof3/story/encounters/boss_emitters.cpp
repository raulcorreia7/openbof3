// [bof3:boss.emitters] Boss encounter PSX primitive emitters (part quads, overlay accents,
// dissolve glow rings, amalgam vertical wipe, drop/dive effects, spinning sprite, and Myria layers).
// Source: bof3-decomp src/overlays/boss/shared/, boss008/16/, boss012/16/, boss025/13/, boss028/16/,
// boss033/16/, boss034/16/, boss054/16/, boss055/16/
#include "bosses_internal.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>

namespace bof3::story::boss::detail {
namespace {

constexpr f32 kTwoPi = 2.0f * std::numbers::pi_v<f32>;
constexpr u32 kBossLayerUi = 1u;
constexpr u32 kBossLayerScene = 2u;
constexpr i32 kBossOtOverlay = 20;
constexpr i32 kBossOtPart = 40;
constexpr u64 kBossTexBase = 0xB500u;
constexpr u32 kBossTexIdShift = 4u;
constexpr u8 kFullAlpha = 0xFFu;
constexpr u8 kNeutralRgb = 0x80u;
constexpr u8 kWhiteRgb = 0xFFu;
constexpr u8 kPhase2Red = 224u;
constexpr u8 kPhase3Red = 255u;
constexpr u8 kPhase3Blue = 96u;
constexpr u8 kPhaseTierThree = 3u;
constexpr f32 kPartSpacingX = 0.75f;
constexpr f32 kPartHalfExtent = 0.35f;
constexpr f32 kSpinAngleScale = 16.0f / 4096.0f;
constexpr f32 kSpinPixelScale = 1.0f / 100.0f;

// BOSS008 Arena Challengers dissolve glow ring parameters.
constexpr usize kRingSegments = 32u;
constexpr usize kChallengerColorCount = 4u;
constexpr f32 kRingRadiusScale = 1.0f / 48.0f;
constexpr u8 kRingDimChannel = 0xBFu;

struct RingTint {
    u8 r = kWhiteRgb;
    u8 g = kWhiteRgb;
    u8 b = kWhiteRgb;
};

constexpr std::array<RingTint, kChallengerColorCount> kChallengerTints{{
    {kRingDimChannel, kWhiteRgb, kRingDimChannel},
    {kWhiteRgb, kRingDimChannel, kWhiteRgb},
    {kWhiteRgb, kRingDimChannel, kRingDimChannel},
    {kWhiteRgb, kWhiteRgb, kRingDimChannel},
}};

// BOSS012 Amalgam wipe sprite parameters.
constexpr f32 kAmalgamWipeWidth = 1.04f;
constexpr f32 kAmalgamWipeHeight = 0.86f;
constexpr f32 kAmalgamWipeMaxProgress = 86.0f;
constexpr u64 kAmalgamWipeTexId = 0xB5C0u;

// BOSS025 Beyd Training turn counter panel.
constexpr f32 kHudPanelWidth = 0.90f;
constexpr f32 kHudPanelHeight = 0.24f;
constexpr f32 kHudPanelOriginX = -0.45f;
constexpr f32 kHudPanelOriginY = 0.72f;
constexpr u64 kTurnCounterTexId = 0xB525u;

// BOSS028 / BOSS054 airborne drop / meteor projectile parameters.
constexpr f32 kDropHeightScale = 1.0f / 2048.0f;
constexpr f32 kDropSpriteHalf = 0.28f;
constexpr f32 kShadowHalfWidth = 0.30f;
constexpr f32 kShadowHalfHeight = 0.12f;
constexpr u8 kShadowRgb = 48u;

// BOSS033 Guardian dive afterimage parameters.
constexpr u8 kAfterimageTintStep = 16u;
constexpr f32 kDiveOffsetScale = 1.0f / 4096.0f;
constexpr u64 kGuardianDiveTexId = 0xB533u;

// BOSS055 Myria layer offsets from g_BossEffectOffsets (padded to 8 for bounds-safe indexing).
constexpr usize kMyriaLayerOffsetCount = 8u;
constexpr f32 kMyriaOffsetScale = 1.0f / 160.0f;

struct LayerOffset {
    f32 x = 0.0f;
    f32 y = 0.0f;
};

constexpr std::array<LayerOffset, kMyriaLayerOffsetCount> kMyriaLayerOffsets{{
    {-47.0f, 41.0f},
    {-60.0f, -73.0f},
    {0.0f, 0.0f},
    {-60.0f, -73.0f},
    {-28.0f, -73.0f},
    {-60.0f, -73.0f},
    {-60.0f, -73.0f},
    {0.0f, 0.0f},
}};

[[nodiscard]] constexpr PsxVertex MakeBossVert(Vec3 pos, ::core::Vec2 uv, u8 r, u8 g, u8 b) noexcept {
    return {.position = pos, .uv = uv, .r = r, .g = g, .b = b, .a = kFullAlpha};
}

} // namespace

void EmitPartQuad(const BossEncounter& program, const BossState& ctx, usize part_idx, PsxPrimEmitter& emitter) {
    const f32 cx = (static_cast<f32>(part_idx) - 0.5f * static_cast<f32>(ctx.part_count - 1u)) * kPartSpacingX;
    const f32 cy = program.parts[part_idx].overlay_layer ? kPartHalfExtent : 0.0f;
    u8 r = kNeutralRgb;
    if (ctx.phase_tier >= kPhaseTierThree) {
        r = kPhase3Red;
    } else if (ctx.phase_tier == 2u) {
        r = kPhase2Red;
    }
    const u8 b = ctx.phase_tier >= kPhaseTierThree ? kPhase3Blue : kNeutralRgb;
    const bool is_overlay = program.parts[part_idx].overlay_layer;
    const PsxAbrMode abr = is_overlay ? PsxAbrMode::Additive : PsxAbrMode::HalfAlpha;
    const std::array<PsxVertex, kPsxQuadVertexCount> quad{{
        MakeBossVert({cx - kPartHalfExtent, cy - kPartHalfExtent, 0.0f}, {0.0f, 0.0f}, r, kNeutralRgb, b),
        MakeBossVert({cx + kPartHalfExtent, cy - kPartHalfExtent, 0.0f}, {1.0f, 0.0f}, r, kNeutralRgb, b),
        MakeBossVert({cx - kPartHalfExtent, cy + kPartHalfExtent, 0.0f}, {0.0f, 1.0f}, r, kNeutralRgb, b),
        MakeBossVert({cx + kPartHalfExtent, cy + kPartHalfExtent, 0.0f}, {1.0f, 1.0f}, r, kNeutralRgb, b),
    }};
    emitter.EmitPolyFt4(quad, kBossTexBase + (static_cast<u64>(program.boss_id) << kBossTexIdShift) + part_idx,
                        is_overlay ? kBossOtOverlay : kBossOtPart, is_overlay ? kBossLayerUi : kBossLayerScene,
                        is_overlay, abr, is_overlay);
}

void EmitOverlayAccent(PsxPrimEmitter& emitter) {
    const std::array<PsxVertex, kPsxTriVertexCount> accent{{
        MakeBossVert({0.0f, kPartHalfExtent, 0.0f}, {0.0f, 0.0f}, kPhase2Red, kNeutralRgb, kPhase3Blue),
        MakeBossVert({-kPartHalfExtent, 0.0f, 0.0f}, {0.0f, 0.0f}, kNeutralRgb, kNeutralRgb, kPhase2Red),
        MakeBossVert({kPartHalfExtent, 0.0f, 0.0f}, {0.0f, 0.0f}, kNeutralRgb, kNeutralRgb, kPhase2Red),
    }};
    emitter.EmitPolyG3(accent, kBossOtOverlay, kBossLayerUi, true, PsxAbrMode::Additive, true);
}

void EmitSpinningSprite(const BossState& ctx, PsxPrimEmitter& emitter) {
    // Rotating and shrinking POLY_FT4 sprite for the Mikba defeat transition.
    const f32 rad = static_cast<f32>(ctx.spin_angle) * kSpinAngleScale * kTwoPi;
    const f32 c = std::cos(rad);
    const f32 s = std::sin(rad);
    const f32 hw = static_cast<f32>(ctx.spin_width) * 0.5f * kSpinPixelScale;
    const f32 hh = static_cast<f32>(ctx.spin_height) * 0.5f * kSpinPixelScale;
    const auto rot = [c, s](f32 x, f32 y) -> Vec3 { return {x * c - y * s, x * s + y * c, 0.0f}; };
    const std::array<PsxVertex, kPsxQuadVertexCount> quad{{
        MakeBossVert(rot(-hw, -hh), {0.0f, 0.0f}, kNeutralRgb, kNeutralRgb, kNeutralRgb),
        MakeBossVert(rot(hw, -hh), {1.0f, 0.0f}, kNeutralRgb, kNeutralRgb, kNeutralRgb),
        MakeBossVert(rot(-hw, hh), {0.0f, 1.0f}, kNeutralRgb, kNeutralRgb, kNeutralRgb),
        MakeBossVert(rot(hw, hh), {1.0f, 1.0f}, kNeutralRgb, kNeutralRgb, kNeutralRgb),
    }};
    emitter.EmitPolyFt4(quad, kBossTexBase + static_cast<u64>(kMikbaWeretiger.human_form_scene_record), kBossOtOverlay,
                        kBossLayerUi, true, PsxAbrMode::HalfAlpha, true);
}

void EmitGlowRing(const BossState& ctx, u8 challenger_variant, PsxPrimEmitter& emitter) {
    // 32-triangle semi-transparent POLY_G3 dissolve ring around Arena Challengers (BOSS008).
    const f32 radius = static_cast<f32>(ctx.ring_radius) * kRingRadiusScale;
    if (radius <= 0.0f) return;
    const RingTint tint = kChallengerTints[static_cast<usize>(challenger_variant) % kChallengerColorCount];
    for (usize i = 0u; i < kRingSegments; ++i) {
        const f32 a0 = (static_cast<f32>(i) / static_cast<f32>(kRingSegments)) * kTwoPi;
        const f32 a1 = (static_cast<f32>((i + 1u) % kRingSegments) / static_cast<f32>(kRingSegments)) * kTwoPi;
        const std::array<PsxVertex, kPsxTriVertexCount> tri{{
            MakeBossVert({0.0f, 0.0f, 0.0f}, {0.0f, 0.0f}, kWhiteRgb, kWhiteRgb, kWhiteRgb),
            MakeBossVert({std::sin(a0) * radius, std::cos(a0) * radius, 0.0f}, {0.0f, 0.0f}, tint.r, tint.g, tint.b),
            MakeBossVert({std::sin(a1) * radius, std::cos(a1) * radius, 0.0f}, {0.0f, 0.0f}, tint.r, tint.g, tint.b),
        }};
        emitter.EmitPolyG3(tri, kBossOtOverlay, kBossLayerUi, true, PsxAbrMode::HalfAlpha, true);
    }
}

void EmitAmalgamWipe(const BossState& ctx, PsxPrimEmitter& emitter) {
    // Vertical SPRT strip + stretched POLY_FT4 fade curtain for Amalgam death (BOSS012).
    const f32 progress = std::clamp(static_cast<f32>(ctx.wipe_progress) / kAmalgamWipeMaxProgress, 0.0f, 1.0f);
    const f32 top_y = (progress - 0.5f) * kAmalgamWipeHeight;
    emitter.EmitSprt({-kAmalgamWipeWidth * 0.5f, top_y, 0.0f}, {kAmalgamWipeWidth, kAmalgamWipeHeight},
                     {0.0f, progress}, {1.0f, 1.0f}, kAmalgamWipeTexId, kBossOtOverlay, kBossLayerUi, kNeutralRgb,
                     kNeutralRgb, kNeutralRgb, true, PsxAbrMode::HalfAlpha, true);
    const std::array<PsxVertex, kPsxQuadVertexCount> curtain{{
        MakeBossVert({-kAmalgamWipeWidth * 0.5f, -kAmalgamWipeHeight, 0.0f}, {0.0f, progress}, kNeutralRgb, kNeutralRgb,
                     kNeutralRgb),
        MakeBossVert({kAmalgamWipeWidth * 0.5f, -kAmalgamWipeHeight, 0.0f}, {1.0f, progress}, kNeutralRgb, kNeutralRgb,
                     kNeutralRgb),
        MakeBossVert({-kAmalgamWipeWidth * 0.5f, top_y, 0.0f}, {0.0f, progress}, kNeutralRgb, kNeutralRgb, kNeutralRgb),
        MakeBossVert({kAmalgamWipeWidth * 0.5f, top_y, 0.0f}, {1.0f, progress}, kNeutralRgb, kNeutralRgb, kNeutralRgb),
    }};
    emitter.EmitPolyFt4(curtain, kAmalgamWipeTexId, kBossOtOverlay, kBossLayerUi, true, PsxAbrMode::HalfAlpha, true);
}

void EmitTurnCounterHud(const BossState& ctx, PsxPrimEmitter& emitter) {
    // Beyd Training 2 remaining-turns event panel frame (BOSS025).
    (void)ctx;
    emitter.EmitSprt({kHudPanelOriginX, kHudPanelOriginY, 0.0f}, {kHudPanelWidth, kHudPanelHeight}, {0.0f, 0.0f},
                     {1.0f, 1.0f}, kTurnCounterTexId, kBossOtOverlay, kBossLayerUi, kNeutralRgb, kNeutralRgb,
                     kNeutralRgb, false, PsxAbrMode::HalfAlpha, false);
}

void EmitDropEffect(const BossState& ctx, u64 texture_key, PsxPrimEmitter& emitter) {
    // Ground shadow + falling/bouncing airborne sprite (BOSS028 Garr Drop, BOSS054 Dragon Lord Barrage).
    const f32 z_lift = std::max(0.0f, static_cast<f32>(ctx.effect_pos_z) * kDropHeightScale);
    const std::array<PsxVertex, kPsxQuadVertexCount> shadow{{
        MakeBossVert({-kShadowHalfWidth, -kShadowHalfHeight, 0.0f}, {0.0f, 0.0f}, kShadowRgb, kShadowRgb, kShadowRgb),
        MakeBossVert({kShadowHalfWidth, -kShadowHalfHeight, 0.0f}, {1.0f, 0.0f}, kShadowRgb, kShadowRgb, kShadowRgb),
        MakeBossVert({-kShadowHalfWidth, kShadowHalfHeight, 0.0f}, {0.0f, 1.0f}, kShadowRgb, kShadowRgb, kShadowRgb),
        MakeBossVert({kShadowHalfWidth, kShadowHalfHeight, 0.0f}, {1.0f, 1.0f}, kShadowRgb, kShadowRgb, kShadowRgb),
    }};
    emitter.EmitPolyG4(shadow, kBossOtPart, kBossLayerScene, true, PsxAbrMode::HalfAlpha, false);

    const std::array<PsxVertex, kPsxQuadVertexCount> body{{
        MakeBossVert({-kDropSpriteHalf, z_lift - kDropSpriteHalf, 0.0f}, {0.0f, 0.0f}, kNeutralRgb, kNeutralRgb,
                     kNeutralRgb),
        MakeBossVert({kDropSpriteHalf, z_lift - kDropSpriteHalf, 0.0f}, {1.0f, 0.0f}, kNeutralRgb, kNeutralRgb,
                     kNeutralRgb),
        MakeBossVert({-kDropSpriteHalf, z_lift + kDropSpriteHalf, 0.0f}, {0.0f, 1.0f}, kNeutralRgb, kNeutralRgb,
                     kNeutralRgb),
        MakeBossVert({kDropSpriteHalf, z_lift + kDropSpriteHalf, 0.0f}, {1.0f, 1.0f}, kNeutralRgb, kNeutralRgb,
                     kNeutralRgb),
    }};
    emitter.EmitPolyFt4(body, kBossTexBase + texture_key, kBossOtOverlay, kBossLayerUi, false, PsxAbrMode::HalfAlpha,
                        false);
}

void EmitDiveAfterimage(const BossState& ctx, PsxPrimEmitter& emitter) {
    // Semi-transparent darkening afterimage trail for Guardian dive charge (BOSS033).
    const u8 shade =
        static_cast<u8>(kWhiteRgb - std::min<u16>(kWhiteRgb, static_cast<u16>(ctx.work_timer * kAfterimageTintStep)));
    const f32 dx = static_cast<f32>(ctx.effect_pos_x) * kDiveOffsetScale;
    const f32 dz = static_cast<f32>(ctx.effect_pos_z) * kDiveOffsetScale;
    const std::array<PsxVertex, kPsxQuadVertexCount> ghost{{
        MakeBossVert({dx - kPartHalfExtent, dz - kPartHalfExtent, 0.0f}, {0.0f, 0.0f}, shade, shade, shade),
        MakeBossVert({dx + kPartHalfExtent, dz - kPartHalfExtent, 0.0f}, {1.0f, 0.0f}, shade, shade, shade),
        MakeBossVert({dx - kPartHalfExtent, dz + kPartHalfExtent, 0.0f}, {0.0f, 1.0f}, shade, shade, shade),
        MakeBossVert({dx + kPartHalfExtent, dz + kPartHalfExtent, 0.0f}, {1.0f, 1.0f}, shade, shade, shade),
    }};
    emitter.EmitPolyFt4(ghost, kGuardianDiveTexId, kBossOtOverlay, kBossLayerUi, true, PsxAbrMode::HalfAlpha, true);
}

void EmitMyriaLayers(const BossEncounter& program, const BossState& ctx, PsxPrimEmitter& emitter) {
    // Multi-layer offset quad assembly for Myria (Lower/Upper/Core + active action/Holocaust overlay).
    const usize count = std::min<usize>(ctx.part_count, kMaxBossParts);
    for (usize i = 0u; i < count; ++i) {
        if (!ctx.parts[i].alive) continue;
        const LayerOffset off = kMyriaLayerOffsets[std::min<usize>(i, kMyriaLayerOffsetCount - 1u)];
        const f32 cx = off.x * kMyriaOffsetScale;
        const f32 cy = off.y * kMyriaOffsetScale;
        const bool is_overlay = program.parts[i].overlay_layer;
        const u8 r = ctx.phase_tier >= kPhaseTierThree ? kPhase3Red : kNeutralRgb;
        const u8 b = ctx.phase_tier >= kPhaseTierThree ? kPhase3Blue : kNeutralRgb;
        const PsxAbrMode abr = is_overlay ? PsxAbrMode::Additive : PsxAbrMode::HalfAlpha;
        const std::array<PsxVertex, kPsxQuadVertexCount> quad{{
            MakeBossVert({cx - kPartHalfExtent, cy - kPartHalfExtent, 0.0f}, {0.0f, 0.0f}, r, kNeutralRgb, b),
            MakeBossVert({cx + kPartHalfExtent, cy - kPartHalfExtent, 0.0f}, {1.0f, 0.0f}, r, kNeutralRgb, b),
            MakeBossVert({cx - kPartHalfExtent, cy + kPartHalfExtent, 0.0f}, {0.0f, 1.0f}, r, kNeutralRgb, b),
            MakeBossVert({cx + kPartHalfExtent, cy + kPartHalfExtent, 0.0f}, {1.0f, 1.0f}, r, kNeutralRgb, b),
        }};
        emitter.EmitPolyFt4(quad, kBossTexBase + (static_cast<u64>(program.boss_id) << kBossTexIdShift) + i,
                            is_overlay ? kBossOtOverlay : kBossOtPart, is_overlay ? kBossLayerUi : kBossLayerScene,
                            is_overlay, abr, is_overlay);
    }
}

} // namespace bof3::story::boss::detail
