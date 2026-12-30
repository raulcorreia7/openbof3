// [bof3:bmagic.emitters] Reusable 3D battle magic primitive pattern emitters.
// Source: bof3-decomp src/overlays/bmagic/shared/
#include "spells_internal.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>

namespace bof3::story::spells::detail {
namespace {

constexpr f32 kPi = std::numbers::pi_v<f32>;
constexpr f32 kTwoPi = 2.0f * kPi;
constexpr u64 kSparkleTexId = 0x5000u;
constexpr u16 kKyrieMagicId = 105u;

// Battle actors render on layer 4; place foreground/over-battler spell FX strictly above layer 4
// so actors never clip spell VFX (e.g., Kyrie 105).
constexpr u32 kSpellLayerBehind = 3u;
constexpr u32 kSpellLayerOver = 5u;
constexpr u32 kSpellLayerForeground = 6u;
constexpr u32 kSpellLayerUiFlash = 7u;

constexpr i32 kRingWedges = 12;
constexpr f32 kRingBaseRadius = 0.55f;
constexpr f32 kRingTickStep = 0.055f;
constexpr f32 kFootOffset = 0.5f;
constexpr f32 kFootClearanceY = 0.06f;
constexpr f32 kBoltHalfWidth = 0.32f;
constexpr f32 kBoltTopY = 3.2f;
constexpr f32 kAuraHalfExtent = 0.95f;
constexpr f32 kSparkleCount = 8.0f;
constexpr f32 kSparkleRiseRate = 0.075f;
constexpr f32 kSparkleSwayAmp = 0.52f;
constexpr f32 kSparklePhaseRate = 0.35f;
constexpr f32 kSparkleSize = 0.42f;
constexpr f32 kOrbitRadius = 0.95f;
constexpr f32 kOrbitAngleStep = 0.25f;
constexpr f32 kOrbitLiftStep = 0.035f;
constexpr f32 kOrbitQuadHalf = 0.28f;
constexpr f32 kFlameColumnHalfW = 0.58f;
constexpr f32 kFlameColumnHeight = 2.6f;
constexpr f32 kStarRayLen = 1.45f;
constexpr f32 kStarRayWidth = 0.16f;
constexpr f32 kTrailArcHeight = 1.15f;
constexpr f32 kTrailHalfW = 0.28f;
constexpr f32 kScreenQuadHalf = 2.2f;
constexpr f32 kUiFlashHalfExtent = 4.8f;
constexpr f32 kUiFlashPeakShade = 128.0f;
constexpr u8 kHalfChannel = 128u;

[[nodiscard]] constexpr std::array<PsxVertex, kPsxQuadVertexCount> MakeCenteredQuad(Vec3 center, f32 half_w, f32 half_h,
                                                                                    u8 r0, u8 r1, u8 g, u8 b) noexcept {
    return {{
        MakeVert({center.x - half_w, center.y - half_h, center.z}, r0, g, b, {0.0f, 0.0f}),
        MakeVert({center.x + half_w, center.y - half_h, center.z}, r0, g, b, {1.0f, 0.0f}),
        MakeVert({center.x - half_w, center.y + half_h, center.z}, r1, g, b, {0.0f, 1.0f}),
        MakeVert({center.x + half_w, center.y + half_h, center.z}, r1, g, b, {1.0f, 1.0f}),
    }};
}

// Rings lie strictly on the battler foot plane (engine Y up); decomp draws its rings
// in the ground X/Y plane, so we map that plane onto X/Z and keep every vertex at the
// same foot height.
[[nodiscard]] f32 FootPlaneY(const SpellState& ctx) noexcept {
    return ctx.target.y - kFootOffset + kFootClearanceY;
}

[[nodiscard]] Vec3 GroundPoint(const SpellState& ctx, f32 angle, f32 radius, f32 foot_y) noexcept {
    return {ctx.target.x + std::cos(angle) * radius, foot_y, ctx.target.z + std::sin(angle) * radius};
}

} // namespace

void EmitRingBurst(const SpellProgram& program, const SpellState& ctx, ::bof3::story::PsxPrimEmitter& emitter) {
    const f32 radius = kRingBaseRadius + static_cast<f32>(ctx.tick) * kRingTickStep;
    const f32 foot_y = FootPlaneY(ctx);
    for (i32 i = 0; i < kRingWedges; ++i) {
        const f32 a0 = (static_cast<f32>(i) / static_cast<f32>(kRingWedges)) * kTwoPi;
        const f32 a1 = (static_cast<f32>(i + 1) / static_cast<f32>(kRingWedges)) * kTwoPi;
        const std::array<PsxVertex, kPsxTriVertexCount> tri{{
            MakeVert({ctx.target.x, foot_y, ctx.target.z}, program.tint_r, program.tint_g, program.tint_b),
            MakeVert(GroundPoint(ctx, a0, radius, foot_y), program.tint_r, program.tint_g, program.tint_b),
            MakeVert(GroundPoint(ctx, a1, radius, foot_y), program.tint_r, program.tint_g, program.tint_b),
        }};
        emitter.EmitPolyG3(tri, kOtOverBattlers, kSpellLayerOver, true, program.abr, true);
    }
}

void EmitBoltBeam(const SpellProgram& program, const SpellState& ctx, ::bof3::story::PsxPrimEmitter& emitter) {
    const std::array<PsxVertex, kPsxQuadVertexCount> quad{{
        MakeVert({ctx.target.x - kBoltHalfWidth, ctx.target.y + kBoltTopY, ctx.target.z}, program.tint_r,
                 program.tint_g, program.tint_b),
        MakeVert({ctx.target.x + kBoltHalfWidth, ctx.target.y + kBoltTopY, ctx.target.z}, program.tint_r,
                 program.tint_g, program.tint_b),
        MakeVert({ctx.target.x - kBoltHalfWidth, ctx.target.y, ctx.target.z}, kBrightChannel, program.tint_g,
                 program.tint_b),
        MakeVert({ctx.target.x + kBoltHalfWidth, ctx.target.y, ctx.target.z}, kBrightChannel, program.tint_g,
                 program.tint_b),
    }};
    emitter.EmitPolyG4(quad, kOtForeground, kSpellLayerForeground, true, program.abr, true);
}

void EmitFlameColumn(const SpellProgram& program, const SpellState& ctx, ::bof3::story::PsxPrimEmitter& emitter) {
    const f32 total = static_cast<f32>(std::max<u16>(1u, program.total_ticks));
    const f32 progress = std::clamp(static_cast<f32>(ctx.tick) / total, 0.0f, 1.0f);
    const f32 fade_in = std::clamp(progress / 0.16f, 0.0f, 1.0f);
    const f32 fade_out = std::clamp((1.0f - progress) / 0.28f, 0.0f, 1.0f);
    const f32 envelope = fade_in * fade_out * fade_out;
    const f32 height = kFlameColumnHeight * std::clamp(0.25f + 0.85f * fade_in, 0.25f, 1.0f);
    const u64 aura_tex = SpellTextureId(program.magic_id);
    const u64 spark_tex = kSparkleTexId + static_cast<u64>(program.magic_id);
    const auto scale_chan = [](u8 base, f32 gain) noexcept -> u8 {
        return static_cast<u8>(std::clamp(static_cast<i32>(static_cast<f32>(base) * gain), 0, 255));
    };
    const u8 hot_r = static_cast<u8>(std::min<u32>(255u, static_cast<u32>(program.tint_r) + 72u));
    const u8 hot_g = static_cast<u8>(std::min<u32>(255u, static_cast<u32>(program.tint_g) + 128u));
    const u8 hot_b = static_cast<u8>(std::min<u32>(255u, static_cast<u32>(program.tint_b) + 64u));

    // Ground elemental scorch ring anchored cleanly at the target foot plane.
    const f32 foot_y = FootPlaneY(ctx);
    const f32 ring_r = 0.88f * (0.55f + 0.45f * fade_in);
    const f32 ring_gain = std::max(0.02f, envelope * 0.90f);
    const u8 ring_r_c = scale_chan(program.tint_r, ring_gain);
    const u8 ring_g_c = scale_chan(program.tint_g, ring_gain);
    const u8 ring_b_c = scale_chan(program.tint_b, ring_gain);
    const std::array<PsxVertex, kPsxQuadVertexCount> base_quad{{
        MakeVert({ctx.target.x - ring_r, foot_y, ctx.target.z - ring_r}, ring_r_c, ring_g_c, ring_b_c, {0.0f, 0.0f}),
        MakeVert({ctx.target.x + ring_r, foot_y, ctx.target.z - ring_r}, ring_r_c, ring_g_c, ring_b_c, {1.0f, 0.0f}),
        MakeVert({ctx.target.x - ring_r, foot_y, ctx.target.z + ring_r}, ring_r_c, ring_g_c, ring_b_c, {0.0f, 1.0f}),
        MakeVert({ctx.target.x + ring_r, foot_y, ctx.target.z + ring_r}, ring_r_c, ring_g_c, ring_b_c, {1.0f, 1.0f}),
    }};
    emitter.EmitPolyFt4(base_quad, aura_tex, kOtOverBattlers, kSpellLayerOver, true, program.abr, true);

    // Rising multi-layered textured flame pillar with hot core and swirling upper tongues.
    constexpr i32 kFlameLayers = 6;
    for (i32 i = 0; i < kFlameLayers; ++i) {
        const f32 frac = static_cast<f32>(i) / static_cast<f32>(kFlameLayers - 1);
        const f32 swirl_phase = static_cast<f32>(ctx.tick) * 0.34f + static_cast<f32>(i) * 1.15f;
        const f32 sway = (0.14f + 0.18f * frac) * (0.65f + 0.35f * fade_in);
        const f32 fx = ctx.target.x + std::cos(swirl_phase) * sway;
        const f32 fz = ctx.target.z + std::sin(swirl_phase) * sway;
        const f32 fy = ctx.target.y - 0.10f + height * frac;
        const f32 w = kFlameColumnHalfW * (1.85f - 0.90f * frac) * (0.75f + 0.25f * std::sin(swirl_phase * 1.5f));
        const f32 h = w * 1.25f;
        const f32 core_mix = std::max(0.0f, 1.0f - frac * 1.35f);
        const f32 gain = std::max(0.02f, envelope * (0.95f - 0.20f * frac));
        const u8 r = scale_chan(
            static_cast<u8>(static_cast<f32>(program.tint_r) * (1.0f - core_mix) + static_cast<f32>(hot_r) * core_mix),
            gain);
        const u8 g = scale_chan(
            static_cast<u8>(static_cast<f32>(program.tint_g) * (1.0f - core_mix) + static_cast<f32>(hot_g) * core_mix),
            gain);
        const u8 b = scale_chan(
            static_cast<u8>(static_cast<f32>(program.tint_b) * (1.0f - core_mix) + static_cast<f32>(hot_b) * core_mix),
            gain);
        emitter.EmitSprt({fx, fy, fz}, {w, h}, {0.0f, 0.0f}, {1.0f, 1.0f}, aura_tex, kOtOverBattlers - i,
                         kSpellLayerOver, r, g, b, true, program.abr, true);
    }

    // Spiraling bright elemental embers rising around the flame pillar.
    const i32 ember_count = static_cast<i32>(kSparkleCount);
    for (i32 i = 0; i < ember_count; ++i) {
        const f32 fi = static_cast<f32>(i);
        const f32 theta = static_cast<f32>(ctx.tick) * 0.30f + fi * (kTwoPi / kSparkleCount);
        const f32 ember_t = std::clamp(progress * 1.20f - fi * 0.03f, 0.0f, 1.0f);
        const f32 ember_fade = std::sin(ember_t * kPi) * fade_out;
        const f32 radius = 0.42f + 0.45f * ember_t;
        const f32 ex = ctx.target.x + std::cos(theta) * radius;
        const f32 ez = ctx.target.z + std::sin(theta) * radius;
        const f32 ey = ctx.target.y - 0.08f + ember_t * (kFlameColumnHeight * 0.92f);
        const f32 sz = 0.38f * (0.55f + 0.45f * ember_fade);
        const f32 gain = std::max(0.02f, ember_fade);
        emitter.EmitSprt({ex, ey, ez}, {sz, sz}, {0.0f, 0.0f}, {1.0f, 1.0f}, spark_tex, kOtForeground,
                         kSpellLayerForeground, scale_chan(hot_r, gain), scale_chan(hot_g, gain),
                         scale_chan(hot_b, gain), true, program.abr, true);
    }
}

void EmitSparkleRise(const SpellProgram& program, const SpellState& ctx, ::bof3::story::PsxPrimEmitter& emitter) {
    const f32 total = static_cast<f32>(std::max<u16>(1u, program.total_ticks));
    const f32 progress = std::clamp(static_cast<f32>(ctx.tick) / total, 0.0f, 1.0f);
    const f32 fade_in = std::clamp(progress / 0.18f, 0.0f, 1.0f);
    const f32 fade_out = std::clamp((1.0f - progress) / 0.28f, 0.0f, 1.0f);
    const f32 envelope = fade_in * fade_out * fade_out;
    const u64 tex_id = kSparkleTexId + static_cast<u64>(program.magic_id);
    const auto scale_chan = [](u8 base, f32 gain) noexcept -> u8 {
        return static_cast<u8>(std::clamp(static_cast<i32>(static_cast<f32>(base) * gain), 0, 255));
    };

    // Inner ring of 6 orbiting holy orbs (3D X/Z swirl with staggered heights & pulsing radius).
    constexpr i32 kOrbCount = 6;
    const f32 orb_radius =
        (program.magic_id == kKyrieMagicId ? 0.82f : 0.62f) * (0.45f + 0.55f * fade_in) * (0.65f + 0.35f * fade_out);
    for (i32 i = 0; i < kOrbCount; ++i) {
        const f32 theta =
            static_cast<f32>(ctx.tick) * 0.22f + static_cast<f32>(i) * (kTwoPi / static_cast<f32>(kOrbCount));
        const f32 ox = ctx.target.x + std::cos(theta) * orb_radius;
        const f32 oz = ctx.target.z + std::sin(theta) * orb_radius;
        const f32 oy = ctx.target.y + 0.15f + 0.35f * std::sin(theta * 2.0f + progress * kTwoPi) + progress * 0.55f;
        const f32 sz = (program.magic_id == kKyrieMagicId ? 0.44f : 0.34f) * (0.65f + 0.35f * fade_out);
        const f32 pulse = 0.72f + 0.28f * std::sin(theta * 3.0f);
        const f32 gain = std::max(0.02f, envelope * pulse);
        emitter.EmitSprt({ox, oy, oz}, {sz, sz}, {0.0f, 0.0f}, {1.0f, 1.0f}, tex_id, kOtForeground,
                         kSpellLayerForeground, scale_chan(program.tint_r, gain), scale_chan(program.tint_g, gain),
                         scale_chan(program.tint_b, gain), true, program.abr, true);
    }

    // Outer spiraling rising motes with per-mote staggered lifetime and soft decay by total_ticks.
    const i32 mote_count = static_cast<i32>(kSparkleCount);
    for (i32 i = 0; i < mote_count; ++i) {
        const f32 fi = static_cast<f32>(i);
        const f32 phase = static_cast<f32>(ctx.tick) * kSparklePhaseRate + fi * (kTwoPi / kSparkleCount);
        const f32 mote_t = std::clamp(progress * 1.15f - fi * 0.03f, 0.0f, 1.0f);
        const f32 mote_fade = std::sin(mote_t * kPi) * fade_out;
        const f32 swirl_r = kSparkleSwayAmp * (0.70f + 0.55f * mote_t);
        const f32 sx = ctx.target.x + std::cos(phase) * swirl_r;
        const f32 sz_z = ctx.target.z + std::sin(phase) * swirl_r * 0.85f;
        const f32 sy = ctx.target.y - 0.15f + mote_t * 1.85f + std::sin(phase * 1.5f) * 0.12f;
        const f32 sz = kSparkleSize * (0.55f + 0.45f * mote_fade);
        const f32 gain = std::max(0.02f, mote_fade);
        emitter.EmitSprt({sx, sy, sz_z}, {sz, sz}, {0.0f, 0.0f}, {1.0f, 1.0f}, tex_id, kOtForeground,
                         kSpellLayerForeground, scale_chan(kBrightChannel, gain), scale_chan(program.tint_g, gain),
                         scale_chan(program.tint_b, gain), true, program.abr, true);
    }

    // Kyrie 105 central radiant holy core blooming cleanly at impact (tick 18) and decaying smoothly to 0 by tick 36.
    if (program.magic_id == kKyrieMagicId) {
        const f32 impact_frac = static_cast<f32>(std::max<u16>(1u, program.impact_tick)) / total;
        const f32 dist_from_impact = std::abs(progress - impact_frac);
        const f32 bloom = std::exp(-dist_from_impact * dist_from_impact * 18.0f) * fade_out;
        const f32 core_sz = 0.65f + 0.75f * bloom;
        const f32 gain = std::max(0.02f, bloom * 1.05f);
        emitter.EmitSprt({ctx.target.x, ctx.target.y + 0.25f, ctx.target.z + 0.08f}, {core_sz, core_sz}, {0.0f, 0.0f},
                         {1.0f, 1.0f}, tex_id, kOtForeground - 2, kSpellLayerForeground, scale_chan(255u, gain),
                         scale_chan(244u, gain), scale_chan(220u, gain), true, program.abr, true);
    }
}

void EmitBuffOrbit(const SpellProgram& program, const SpellState& ctx, ::bof3::story::PsxPrimEmitter& emitter) {
    const f32 angle = static_cast<f32>(ctx.tick) * kOrbitAngleStep;
    const Vec3 center{ctx.target.x + std::cos(angle) * kOrbitRadius,
                      ctx.target.y + static_cast<f32>(ctx.tick) * kOrbitLiftStep,
                      ctx.target.z + std::sin(angle) * kOrbitRadius};
    emitter.EmitPolyG4(MakeCenteredQuad(center, kOrbitQuadHalf, kOrbitQuadHalf, program.tint_r, program.tint_r,
                                        program.tint_g, program.tint_b),
                       kOtOverBattlers, kSpellLayerOver, true, program.abr, true);
}

void EmitTexturedAura(const SpellProgram& program, const SpellState& ctx, ::bof3::story::PsxPrimEmitter& emitter,
                      u32 layer, i32 ot_z) {
    const u32 remapped_layer = (layer == kLayerForeground)     ? kSpellLayerForeground
                               : (layer == kLayerOverBattlers) ? kSpellLayerOver
                                                               : kSpellLayerBehind;
    emitter.EmitPolyFt4(MakeCenteredQuad(ctx.target, kAuraHalfExtent, kAuraHalfExtent, program.tint_r, program.tint_r,
                                         program.tint_g, program.tint_b),
                        SpellTextureId(program.magic_id), ot_z, remapped_layer, true, program.abr, true);
}

void EmitStarFan(const SpellProgram& program, const SpellState& ctx, ::bof3::story::PsxPrimEmitter& emitter) {
    const f32 base_angle = static_cast<f32>(ctx.tick) * kOrbitAngleStep;
    for (i32 i = 0; i < kRingWedges; ++i) {
        const f32 a = base_angle + (static_cast<f32>(i) / static_cast<f32>(kRingWedges)) * kTwoPi;
        const f32 dx = std::cos(a) * kStarRayLen;
        const f32 dy = std::sin(a) * kStarRayLen;
        const f32 px = -std::sin(a) * kStarRayWidth;
        const f32 py = std::cos(a) * kStarRayWidth;
        const std::array<PsxVertex, kPsxTriVertexCount> tri{{
            MakeVert(ctx.target, kBrightChannel, kBrightChannel, kBrightChannel),
            MakeVert({ctx.target.x + dx + px, ctx.target.y + dy + py, ctx.target.z}, program.tint_r, program.tint_g,
                     program.tint_b),
            MakeVert({ctx.target.x + dx - px, ctx.target.y + dy - py, ctx.target.z}, program.tint_r, program.tint_g,
                     program.tint_b),
        }};
        emitter.EmitPolyG3(tri, kOtForeground, kSpellLayerForeground, true, program.abr, true);
    }
}

void EmitTrailArc(const SpellProgram& program, const SpellState& ctx, ::bof3::story::PsxPrimEmitter& emitter) {
    const f32 t =
        std::clamp(static_cast<f32>(ctx.tick) / static_cast<f32>(std::max<u16>(1u, program.total_ticks)), 0.0f, 1.0f);
    const Vec3 pos{ctx.origin.x + (ctx.target.x - ctx.origin.x) * t,
                   ctx.origin.y + (ctx.target.y - ctx.origin.y) * t + std::sin(t * kPi) * kTrailArcHeight,
                   ctx.origin.z + (ctx.target.z - ctx.origin.z) * t};
    emitter.EmitPolyG4(
        MakeCenteredQuad(pos, kTrailHalfW, kTrailHalfW, program.tint_r, kHalfChannel, program.tint_g, program.tint_b),
        kOtOverBattlers, kSpellLayerOver, true, program.abr, true);
}

void EmitScreenWave(const SpellProgram& program, const SpellState& ctx, ::bof3::story::PsxPrimEmitter& emitter) {
    emitter.EmitPolyG4(MakeCenteredQuad(ctx.target, kScreenQuadHalf, kScreenQuadHalf, program.tint_r, program.tint_r,
                                        program.tint_g, program.tint_b),
                       kOtBehindBattlers, kSpellLayerBehind, true, program.abr, true);
}

// Split-UI additive spell flashes are emitted on the dedicated UI layer only. They never
// write depth or replace scene lighting, so FlashSafetyGovernor can attenuate the flash
// intensity on this layer without erasing world shadows.
void EmitSplitUiAdditiveFlash(const SpellProgram& program, const SpellState& ctx,
                              ::bof3::story::PsxPrimEmitter& emitter) {
    const f32 progress = static_cast<f32>(ctx.tick) / static_cast<f32>(std::max<u16>(1u, program.total_ticks));
    const f32 fade = std::clamp(1.0f - progress, 0.0f, 1.0f);
    const u8 shade = static_cast<u8>(
        std::clamp(static_cast<i32>(static_cast<f32>(program.tint_r) * fade), 0, static_cast<i32>(kUiFlashPeakShade)));
    const u8 green =
        static_cast<u8>(std::clamp(static_cast<i32>(static_cast<f32>(program.tint_g) * fade * 0.5f), 0, 255));
    const u8 blue =
        static_cast<u8>(std::clamp(static_cast<i32>(static_cast<f32>(program.tint_b) * fade * 0.5f), 0, 255));
    const std::array<PsxVertex, kPsxQuadVertexCount> quad{{
        MakeVert({ctx.target.x - kUiFlashHalfExtent, ctx.target.y - kUiFlashHalfExtent, ctx.target.z}, shade, green,
                 blue),
        MakeVert({ctx.target.x + kUiFlashHalfExtent, ctx.target.y - kUiFlashHalfExtent, ctx.target.z}, shade, green,
                 blue),
        MakeVert({ctx.target.x - kUiFlashHalfExtent, ctx.target.y + kUiFlashHalfExtent, ctx.target.z}, shade, green,
                 blue),
        MakeVert({ctx.target.x + kUiFlashHalfExtent, ctx.target.y + kUiFlashHalfExtent, ctx.target.z}, shade, green,
                 blue),
    }};
    emitter.EmitPolyG4(quad, kOtUiFlash, kSpellLayerUiFlash, true, PsxAbrMode::Additive, true);
}

void EmitPatternForTick(const SpellProgram& program, SpellState& ctx, SpellStepResult& result) {
    if (ctx.prim_emitter == nullptr) return;
    SpellPattern pattern = program.pattern;
    SpellBeatKind beat_kind = SpellBeatKind::Release;
    if (program.beat_count > 0u && ctx.beat_index < program.beat_count) {
        const SpellBeat& beat = program.beats[ctx.beat_index];
        pattern = beat.pattern;
        beat_kind = beat.kind;
    }
    switch (pattern) {
    case SpellPattern::RingBurst:
        EmitRingBurst(program, ctx, *ctx.prim_emitter);
        break;
    case SpellPattern::BoltBeam:
        EmitBoltBeam(program, ctx, *ctx.prim_emitter);
        break;
    case SpellPattern::FlameColumn:
        EmitFlameColumn(program, ctx, *ctx.prim_emitter);
        break;
    case SpellPattern::SparkleRise:
        EmitSparkleRise(program, ctx, *ctx.prim_emitter);
        break;
    case SpellPattern::BuffOrbit:
        EmitBuffOrbit(program, ctx, *ctx.prim_emitter);
        break;
    case SpellPattern::DarkRingDisc:
        EmitRingBurst(program, ctx, *ctx.prim_emitter);
        EmitTexturedAura(program, ctx, *ctx.prim_emitter, kLayerBehindBattlers, kOtBehindBattlers);
        break;
    case SpellPattern::StarFan:
        EmitStarFan(program, ctx, *ctx.prim_emitter);
        break;
    case SpellPattern::TrailArc:
        EmitTrailArc(program, ctx, *ctx.prim_emitter);
        break;
    case SpellPattern::TexturedAura:
        EmitTexturedAura(program, ctx, *ctx.prim_emitter, kLayerOverBattlers, kOtOverBattlers);
        break;
    case SpellPattern::DragonShift:
        EmitTexturedAura(program, ctx, *ctx.prim_emitter, kLayerForeground, kOtForeground);
        break;
    case SpellPattern::ScreenWave:
        EmitScreenWave(program, ctx, *ctx.prim_emitter);
        break;
    }

    if (program.split_ui_additive_flash && beat_kind == SpellBeatKind::Fade) {
        EmitSplitUiAdditiveFlash(program, ctx, *ctx.prim_emitter);
        ctx.split_ui_flash_active = true;
        result.split_ui_flash = true;
    }
}

} // namespace bof3::story::spells::detail
