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

constexpr i32 kRingWedges = 4;
constexpr f32 kRingBaseRadius = 0.25f;
constexpr f32 kRingTickStep = 0.04f;
constexpr f32 kFootOffset = 0.5f;
constexpr f32 kBoltHalfWidth = 0.14f;
constexpr f32 kBoltTopY = 2.4f;
constexpr f32 kAuraHalfExtent = 0.45f;
constexpr f32 kSparkleCount = 4.0f;
constexpr f32 kSparkleRiseRate = 0.06f;
constexpr f32 kSparkleSwayAmp = 0.18f;
constexpr f32 kSparklePhaseRate = 0.35f;
constexpr f32 kSparkleSize = 0.18f;
constexpr f32 kOrbitRadius = 0.65f;
constexpr f32 kOrbitAngleStep = 0.25f;
constexpr f32 kOrbitLiftStep = 0.03f;
constexpr f32 kOrbitQuadHalf = 0.12f;
constexpr f32 kFlameColumnHalfW = 0.28f;
constexpr f32 kFlameColumnHeight = 1.8f;
constexpr f32 kStarRayLen = 0.85f;
constexpr f32 kStarRayWidth = 0.08f;
constexpr f32 kTrailArcHeight = 0.8f;
constexpr f32 kTrailHalfW = 0.12f;
constexpr f32 kScreenQuadHalf = 1.6f;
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
    return std::max(0.0f, ctx.target.y - kFootOffset);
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
        emitter.EmitPolyG3(tri, kOtOverBattlers, kLayerOverBattlers, true, program.abr, true);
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
    emitter.EmitPolyG4(quad, kOtForeground, kLayerForeground, true, program.abr, true);
}

void EmitFlameColumn(const SpellProgram& program, const SpellState& ctx, ::bof3::story::PsxPrimEmitter& emitter) {
    const f32 frac =
        std::clamp(static_cast<f32>(ctx.tick) / static_cast<f32>(std::max<u16>(1u, program.total_ticks)), 0.1f, 1.0f);
    const f32 height = kFlameColumnHeight * frac;
    const std::array<PsxVertex, kPsxTriVertexCount> tri{{
        MakeVert({ctx.target.x - kFlameColumnHalfW, ctx.target.y, ctx.target.z}, program.tint_r, program.tint_g,
                 program.tint_b),
        MakeVert({ctx.target.x + kFlameColumnHalfW, ctx.target.y, ctx.target.z}, program.tint_r, program.tint_g,
                 program.tint_b),
        MakeVert({ctx.target.x, ctx.target.y + height, ctx.target.z}, kBrightChannel, kBrightChannel, program.tint_b),
    }};
    emitter.EmitPolyG3(tri, kOtOverBattlers, kLayerOverBattlers, true, program.abr, true);
}

void EmitSparkleRise(const SpellProgram& program, const SpellState& ctx, ::bof3::story::PsxPrimEmitter& emitter) {
    const i32 count = static_cast<i32>(kSparkleCount);
    for (i32 i = 0; i < count; ++i) {
        const f32 phase =
            static_cast<f32>(ctx.tick) * kSparklePhaseRate + static_cast<f32>(i) * (kTwoPi / kSparkleCount);
        const f32 sx = ctx.target.x + std::sin(phase) * kSparkleSwayAmp;
        const f32 sy = ctx.target.y + static_cast<f32>(ctx.tick) * kSparkleRiseRate;
        emitter.EmitSprt({sx, sy, ctx.target.z}, {kSparkleSize, kSparkleSize}, {0.0f, 0.0f}, {1.0f, 1.0f},
                         kSparkleTexId + static_cast<u64>(program.magic_id), kOtForeground, kLayerForeground,
                         program.tint_r, program.tint_g, program.tint_b, true, program.abr, true);
    }
}

void EmitBuffOrbit(const SpellProgram& program, const SpellState& ctx, ::bof3::story::PsxPrimEmitter& emitter) {
    const f32 angle = static_cast<f32>(ctx.tick) * kOrbitAngleStep;
    const Vec3 center{ctx.target.x + std::cos(angle) * kOrbitRadius,
                      ctx.target.y + static_cast<f32>(ctx.tick) * kOrbitLiftStep,
                      ctx.target.z + std::sin(angle) * kOrbitRadius};
    emitter.EmitPolyG4(MakeCenteredQuad(center, kOrbitQuadHalf, kOrbitQuadHalf, program.tint_r, program.tint_r,
                                        program.tint_g, program.tint_b),
                       kOtOverBattlers, kLayerOverBattlers, true, program.abr, true);
}

void EmitTexturedAura(const SpellProgram& program, const SpellState& ctx, ::bof3::story::PsxPrimEmitter& emitter,
                      u32 layer, i32 ot_z) {
    emitter.EmitPolyFt4(MakeCenteredQuad(ctx.target, kAuraHalfExtent, kAuraHalfExtent, program.tint_r, program.tint_r,
                                         program.tint_g, program.tint_b),
                        SpellTextureId(program.magic_id), ot_z, layer, true, program.abr, true);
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
        emitter.EmitPolyG3(tri, kOtForeground, kLayerForeground, true, program.abr, true);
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
        kOtOverBattlers, kLayerOverBattlers, true, program.abr, true);
}

void EmitScreenWave(const SpellProgram& program, const SpellState& ctx, ::bof3::story::PsxPrimEmitter& emitter) {
    emitter.EmitPolyG4(MakeCenteredQuad(ctx.target, kScreenQuadHalf, kScreenQuadHalf, program.tint_r, program.tint_r,
                                        program.tint_g, program.tint_b),
                       kOtBehindBattlers, kLayerBehindBattlers, true, program.abr, true);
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
    emitter.EmitPolyG4(quad, kOtUiFlash, kLayerUiFlash, true, PsxAbrMode::Additive, true);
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
