// [bof3:boss.emitters] Boss encounter PSX primitive emitters (part quads, overlay accents, spinning defeat sprite).
// Source: bof3-decomp src/overlays/boss/shared/
#include "bosses_internal.hpp"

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
constexpr u8 kPhase2Red = 224u;
constexpr u8 kPhase3Red = 255u;
constexpr u8 kPhase3Blue = 96u;
constexpr u8 kPhaseTierThree = 3u;
constexpr f32 kPartSpacingX = 0.75f;
constexpr f32 kPartHalfExtent = 0.35f;
constexpr f32 kSpinAngleScale = 16.0f / 4096.0f;
constexpr f32 kSpinPixelScale = 1.0f / 100.0f;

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

} // namespace bof3::story::boss::detail
