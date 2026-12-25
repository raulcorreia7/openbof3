// [bof3:bmagic.shared] Source: BMAGIC (emi/bmagic/ :: BMagicSharedStepTick, BMagicStepWhelpBreath)
#include <bof3/story/data/bmagic_program.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>

namespace bof3::story::spells {
namespace {

constexpr f32 kPi = std::numbers::pi_v<f32>;
constexpr f32 kTwoPi = 2.0f * kPi;
constexpr u32 kLayerForeground = 1u;
constexpr u32 kLayerOverBattlers = 2u;
constexpr u32 kLayerBehindBattlers = 3u;
constexpr i32 kOtForeground = 16;
constexpr i32 kOtOverBattlers = 32;
constexpr i32 kOtBehindBattlers = 48;
constexpr u64 kDefaultSpellTexId = 0xB000u;
constexpr u64 kDragonShiftTexId = 0xD000u;
constexpr u64 kSparkleTexId = 0x5000u;
constexpr u32 kFadeFlagActive = 1u;

constexpr i32 kRingWedges = 4;
constexpr f32 kRingBaseRadius = 0.25f;
constexpr f32 kRingTickStep = 0.04f;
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
constexpr f32 kBreathBaseHalf = 0.10f;
constexpr f32 kBreathTipHalf = 0.28f;
constexpr f32 kBreathMinFrac = 0.12f;
constexpr f32 kBreathPuffSize = 0.42f;
constexpr f32 kDragonPillarHalf = 0.55f;
constexpr f32 kDragonPillarHeight = 2.2f;
constexpr u8 kFullAlpha = 0xFFu;
constexpr u8 kHalfChannel = 128u;
constexpr u8 kBrightChannel = 240u;

[[nodiscard]] u64 SpellTextureId(u16 magic_id) noexcept {
    return kDefaultSpellTexId + static_cast<u64>(magic_id);
}

void EmitRingBurst(const BMagicProgram& program, const BMagicContext& ctx, PsxPrimEmitter& emitter) {
    const f32 radius = kRingBaseRadius + static_cast<f32>(ctx.tick) * kRingTickStep;
    for (i32 i = 0; i < kRingWedges; ++i) {
        const f32 a0 = (static_cast<f32>(i) / static_cast<f32>(kRingWedges)) * kTwoPi;
        const f32 a1 = (static_cast<f32>(i + 1) / static_cast<f32>(kRingWedges)) * kTwoPi;
        const std::array<PsxVertex, kPsxTriVertexCount> tri{{
            {.position = ctx.target, .r = program.tint_r, .g = program.tint_g, .b = program.tint_b, .a = kFullAlpha},
            {.position = {ctx.target.x + std::cos(a0) * radius, ctx.target.y + std::sin(a0) * radius, ctx.target.z},
             .r = program.tint_r,
             .g = program.tint_g,
             .b = program.tint_b,
             .a = kFullAlpha},
            {.position = {ctx.target.x + std::cos(a1) * radius, ctx.target.y + std::sin(a1) * radius, ctx.target.z},
             .r = program.tint_r,
             .g = program.tint_g,
             .b = program.tint_b,
             .a = kFullAlpha},
        }};
        emitter.EmitPolyG3(tri, kOtOverBattlers, kLayerOverBattlers, true, program.abr, true);
    }
}

void EmitBoltBeam(const BMagicProgram& program, const BMagicContext& ctx, PsxPrimEmitter& emitter) {
    const std::array<PsxVertex, kPsxQuadVertexCount> quad{{
        {.position = {ctx.target.x - kBoltHalfWidth, ctx.target.y + kBoltTopY, ctx.target.z},
         .r = program.tint_r,
         .g = program.tint_g,
         .b = program.tint_b,
         .a = kFullAlpha},
        {.position = {ctx.target.x + kBoltHalfWidth, ctx.target.y + kBoltTopY, ctx.target.z},
         .r = program.tint_r,
         .g = program.tint_g,
         .b = program.tint_b,
         .a = kFullAlpha},
        {.position = {ctx.target.x - kBoltHalfWidth, ctx.target.y, ctx.target.z},
         .r = kBrightChannel,
         .g = program.tint_g,
         .b = program.tint_b,
         .a = kFullAlpha},
        {.position = {ctx.target.x + kBoltHalfWidth, ctx.target.y, ctx.target.z},
         .r = kBrightChannel,
         .g = program.tint_g,
         .b = program.tint_b,
         .a = kFullAlpha},
    }};
    emitter.EmitPolyG4(quad, kOtForeground, kLayerForeground, true, program.abr, true);
}

void EmitFlameColumn(const BMagicProgram& program, const BMagicContext& ctx, PsxPrimEmitter& emitter) {
    const f32 frac =
        std::clamp(static_cast<f32>(ctx.tick) / static_cast<f32>(std::max<u16>(1u, program.total_ticks)), 0.1f, 1.0f);
    const f32 height = kFlameColumnHeight * frac;
    const std::array<PsxVertex, kPsxTriVertexCount> tri{{
        {.position = {ctx.target.x - kFlameColumnHalfW, ctx.target.y, ctx.target.z},
         .r = program.tint_r,
         .g = program.tint_g,
         .b = program.tint_b,
         .a = kFullAlpha},
        {.position = {ctx.target.x + kFlameColumnHalfW, ctx.target.y, ctx.target.z},
         .r = program.tint_r,
         .g = program.tint_g,
         .b = program.tint_b,
         .a = kFullAlpha},
        {.position = {ctx.target.x, ctx.target.y + height, ctx.target.z},
         .r = kBrightChannel,
         .g = kBrightChannel,
         .b = program.tint_b,
         .a = kFullAlpha},
    }};
    emitter.EmitPolyG3(tri, kOtOverBattlers, kLayerOverBattlers, true, program.abr, true);
}

void EmitSparkleRise(const BMagicProgram& program, const BMagicContext& ctx, PsxPrimEmitter& emitter) {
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

void EmitBuffOrbit(const BMagicProgram& program, const BMagicContext& ctx, PsxPrimEmitter& emitter) {
    const f32 angle = static_cast<f32>(ctx.tick) * kOrbitAngleStep;
    const f32 ox = ctx.target.x + std::cos(angle) * kOrbitRadius;
    const f32 oy = ctx.target.y + static_cast<f32>(ctx.tick) * kOrbitLiftStep;
    const f32 oz = ctx.target.z + std::sin(angle) * kOrbitRadius;
    const std::array<PsxVertex, kPsxQuadVertexCount> quad{{
        {.position = {ox - kOrbitQuadHalf, oy - kOrbitQuadHalf, oz},
         .r = program.tint_r,
         .g = program.tint_g,
         .b = program.tint_b,
         .a = kFullAlpha},
        {.position = {ox + kOrbitQuadHalf, oy - kOrbitQuadHalf, oz},
         .r = program.tint_r,
         .g = program.tint_g,
         .b = program.tint_b,
         .a = kFullAlpha},
        {.position = {ox - kOrbitQuadHalf, oy + kOrbitQuadHalf, oz},
         .r = program.tint_r,
         .g = program.tint_g,
         .b = program.tint_b,
         .a = kFullAlpha},
        {.position = {ox + kOrbitQuadHalf, oy + kOrbitQuadHalf, oz},
         .r = program.tint_r,
         .g = program.tint_g,
         .b = program.tint_b,
         .a = kFullAlpha},
    }};
    emitter.EmitPolyG4(quad, kOtOverBattlers, kLayerOverBattlers, true, program.abr, true);
}

void EmitTexturedAura(const BMagicProgram& program, const BMagicContext& ctx, PsxPrimEmitter& emitter, u32 layer,
                      i32 ot_z) {
    const std::array<PsxVertex, kPsxQuadVertexCount> quad{{
        {.position = {ctx.target.x - kAuraHalfExtent, ctx.target.y - kAuraHalfExtent, ctx.target.z},
         .uv = {0.0f, 0.0f},
         .r = program.tint_r,
         .g = program.tint_g,
         .b = program.tint_b,
         .a = kFullAlpha},
        {.position = {ctx.target.x + kAuraHalfExtent, ctx.target.y - kAuraHalfExtent, ctx.target.z},
         .uv = {1.0f, 0.0f},
         .r = program.tint_r,
         .g = program.tint_g,
         .b = program.tint_b,
         .a = kFullAlpha},
        {.position = {ctx.target.x - kAuraHalfExtent, ctx.target.y + kAuraHalfExtent, ctx.target.z},
         .uv = {0.0f, 1.0f},
         .r = program.tint_r,
         .g = program.tint_g,
         .b = program.tint_b,
         .a = kFullAlpha},
        {.position = {ctx.target.x + kAuraHalfExtent, ctx.target.y + kAuraHalfExtent, ctx.target.z},
         .uv = {1.0f, 1.0f},
         .r = program.tint_r,
         .g = program.tint_g,
         .b = program.tint_b,
         .a = kFullAlpha},
    }};
    emitter.EmitPolyFt4(quad, SpellTextureId(program.magic_id), ot_z, layer, true, program.abr, true);
}

void EmitStarFan(const BMagicProgram& program, const BMagicContext& ctx, PsxPrimEmitter& emitter) {
    const f32 base_angle = static_cast<f32>(ctx.tick) * kOrbitAngleStep;
    for (i32 i = 0; i < kRingWedges; ++i) {
        const f32 a = base_angle + (static_cast<f32>(i) / static_cast<f32>(kRingWedges)) * kTwoPi;
        const f32 dx = std::cos(a) * kStarRayLen;
        const f32 dy = std::sin(a) * kStarRayLen;
        const f32 px = -std::sin(a) * kStarRayWidth;
        const f32 py = std::cos(a) * kStarRayWidth;
        const std::array<PsxVertex, kPsxTriVertexCount> tri{{
            {.position = ctx.target, .r = kBrightChannel, .g = kBrightChannel, .b = kBrightChannel, .a = kFullAlpha},
            {.position = {ctx.target.x + dx + px, ctx.target.y + dy + py, ctx.target.z},
             .r = program.tint_r,
             .g = program.tint_g,
             .b = program.tint_b,
             .a = kFullAlpha},
            {.position = {ctx.target.x + dx - px, ctx.target.y + dy - py, ctx.target.z},
             .r = program.tint_r,
             .g = program.tint_g,
             .b = program.tint_b,
             .a = kFullAlpha},
        }};
        emitter.EmitPolyG3(tri, kOtForeground, kLayerForeground, true, program.abr, true);
    }
}

void EmitTrailArc(const BMagicProgram& program, const BMagicContext& ctx, PsxPrimEmitter& emitter) {
    const f32 t =
        std::clamp(static_cast<f32>(ctx.tick) / static_cast<f32>(std::max<u16>(1u, program.total_ticks)), 0.0f, 1.0f);
    const f32 px = ctx.origin.x + (ctx.target.x - ctx.origin.x) * t;
    const f32 py = ctx.origin.y + (ctx.target.y - ctx.origin.y) * t + std::sin(t * kPi) * kTrailArcHeight;
    const f32 pz = ctx.origin.z + (ctx.target.z - ctx.origin.z) * t;
    const std::array<PsxVertex, kPsxQuadVertexCount> quad{{
        {.position = {px - kTrailHalfW, py - kTrailHalfW, pz},
         .r = program.tint_r,
         .g = program.tint_g,
         .b = program.tint_b,
         .a = kFullAlpha},
        {.position = {px + kTrailHalfW, py - kTrailHalfW, pz},
         .r = program.tint_r,
         .g = program.tint_g,
         .b = program.tint_b,
         .a = kFullAlpha},
        {.position = {px - kTrailHalfW, py + kTrailHalfW, pz},
         .r = kHalfChannel,
         .g = program.tint_g,
         .b = program.tint_b,
         .a = kFullAlpha},
        {.position = {px + kTrailHalfW, py + kTrailHalfW, pz},
         .r = kHalfChannel,
         .g = program.tint_g,
         .b = program.tint_b,
         .a = kFullAlpha},
    }};
    emitter.EmitPolyG4(quad, kOtOverBattlers, kLayerOverBattlers, true, program.abr, true);
}

void EmitScreenWave(const BMagicProgram& program, const BMagicContext& ctx, PsxPrimEmitter& emitter) {
    const std::array<PsxVertex, kPsxQuadVertexCount> quad{{
        {.position = {ctx.target.x - kScreenQuadHalf, ctx.target.y - kScreenQuadHalf, ctx.target.z},
         .r = program.tint_r,
         .g = program.tint_g,
         .b = program.tint_b,
         .a = kFullAlpha},
        {.position = {ctx.target.x + kScreenQuadHalf, ctx.target.y - kScreenQuadHalf, ctx.target.z},
         .r = program.tint_r,
         .g = program.tint_g,
         .b = program.tint_b,
         .a = kFullAlpha},
        {.position = {ctx.target.x - kScreenQuadHalf, ctx.target.y + kScreenQuadHalf, ctx.target.z},
         .r = program.tint_r,
         .g = program.tint_g,
         .b = program.tint_b,
         .a = kFullAlpha},
        {.position = {ctx.target.x + kScreenQuadHalf, ctx.target.y + kScreenQuadHalf, ctx.target.z},
         .r = program.tint_r,
         .g = program.tint_g,
         .b = program.tint_b,
         .a = kFullAlpha},
    }};
    emitter.EmitPolyG4(quad, kOtBehindBattlers, kLayerBehindBattlers, true, program.abr, true);
}

void ApplySharedFadeAndCamera(const BMagicProgram& program, BMagicContext& ctx, BMagicStepResult& result) {
    if (program.has_palette_fade && ctx.prim_emitter != nullptr && ctx.fade_mode == 0u) {
        const BMagicPaletteFadeStep step =
            BMagicRules::StepPaletteFade(BMagicPaletteFadeDirection::Brighten, ctx.fade_count, ctx.fade_mode);
        if (ctx.active_fade_slot != PsxPrimEmitter::kInvalidFadeSlot) {
            ctx.prim_emitter->FreePaletteFade(ctx.active_fade_slot);
        }
        ctx.active_fade_slot = ctx.prim_emitter->AllocPaletteFade(
            static_cast<u64>(program.magic_id), static_cast<i32>(step.delta), static_cast<i32>(step.delta),
            static_cast<i32>(step.delta), kFadeFlagActive);
        result.palette_faded = ctx.active_fade_slot != PsxPrimEmitter::kInvalidFadeSlot;
    }

    if (program.has_camera_shake) {
        if (ctx.tick < program.total_ticks) {
            ctx.camera_pitch = static_cast<i16>(
                ctx.camera_pitch + ((ctx.tick & 1u) != 0u ? kBMagicCameraShakeDelta : -kBMagicCameraShakeDelta));
            result.camera_shook = true;
        } else {
            ctx.camera_pitch = kBMagicDefaultCameraPitch;
        }
    }
}

void FinalizeImpactAndEnd(const BMagicProgram& program, BMagicContext& ctx, BMagicStepResult& result) {
    if (!ctx.impact_fired && ctx.tick >= program.impact_tick) {
        ctx.impact_fired = true;
        result.impact_now = true;
    }
    if (ctx.tick >= program.total_ticks) {
        ctx.finished = true;
        result.finished = true;
        if (ctx.prim_emitter != nullptr && ctx.active_fade_slot != PsxPrimEmitter::kInvalidFadeSlot) {
            ctx.prim_emitter->FreePaletteFade(ctx.active_fade_slot);
            ctx.active_fade_slot = PsxPrimEmitter::kInvalidFadeSlot;
        }
        if (program.has_camera_shake) {
            ctx.camera_pitch = kBMagicDefaultCameraPitch;
        }
    }
}

} // namespace

void BMagicBegin(BMagicContext& ctx, const BMagicProgram& program, Vec3 origin, Vec3 target,
                 PsxPrimEmitter* emitter) noexcept {
    ctx = BMagicContext{};
    ctx.magic_id = program.magic_id;
    ctx.origin = origin;
    ctx.target = target;
    ctx.camera_pitch = kBMagicDefaultCameraPitch;
    ctx.fade_count = BMagicRules::kPaletteFadeFrames;
    ctx.prim_emitter = emitter;
}

BMagicStepResult BMagicSharedStepTick(const BMagicProgram& program, BMagicContext& ctx) {
    BMagicStepResult result{};
    if (ctx.finished) {
        result.finished = true;
        return result;
    }

    ++ctx.tick;
    ApplySharedFadeAndCamera(program, ctx, result);

    if (ctx.prim_emitter != nullptr) {
        switch (program.pattern) {
        case BMagicPrimPattern::RingBurst:
            EmitRingBurst(program, ctx, *ctx.prim_emitter);
            break;
        case BMagicPrimPattern::BoltBeam:
            EmitBoltBeam(program, ctx, *ctx.prim_emitter);
            break;
        case BMagicPrimPattern::FlameColumn:
            EmitFlameColumn(program, ctx, *ctx.prim_emitter);
            break;
        case BMagicPrimPattern::SparkleRise:
            EmitSparkleRise(program, ctx, *ctx.prim_emitter);
            break;
        case BMagicPrimPattern::BuffOrbit:
            EmitBuffOrbit(program, ctx, *ctx.prim_emitter);
            break;
        case BMagicPrimPattern::DarkRingDisc:
            EmitRingBurst(program, ctx, *ctx.prim_emitter);
            EmitTexturedAura(program, ctx, *ctx.prim_emitter, kLayerBehindBattlers, kOtBehindBattlers);
            break;
        case BMagicPrimPattern::StarFan:
            EmitStarFan(program, ctx, *ctx.prim_emitter);
            break;
        case BMagicPrimPattern::TrailArc:
            EmitTrailArc(program, ctx, *ctx.prim_emitter);
            break;
        case BMagicPrimPattern::TexturedAura:
            EmitTexturedAura(program, ctx, *ctx.prim_emitter, kLayerOverBattlers, kOtOverBattlers);
            break;
        case BMagicPrimPattern::DragonShift:
            EmitTexturedAura(program, ctx, *ctx.prim_emitter, kLayerForeground, kOtForeground);
            break;
        case BMagicPrimPattern::ScreenWave:
            EmitScreenWave(program, ctx, *ctx.prim_emitter);
            break;
        }
    }

    FinalizeImpactAndEnd(program, ctx, result);
    return result;
}

BMagicStepResult BMagicStepWhelpBreath(const BMagicProgram& program, BMagicContext& ctx) {
    BMagicStepResult result{};
    if (ctx.finished) {
        result.finished = true;
        return result;
    }

    ++ctx.tick;
    ApplySharedFadeAndCamera(program, ctx, result);

    const WhelpBreath breath{};
    if (ctx.whelp_stream.step == 0u) {
        ctx.whelp_stream = breath.Grow(ctx.whelp_stream);
    }

    if (ctx.prim_emitter != nullptr) {
        const i32 segments = std::max<i32>(1, static_cast<i32>(ctx.whelp_stream.segments));
        const i32 max_seg = static_cast<i32>(WhelpBreath::kDefaultGrowthTicks * WhelpBreath::kDefaultSegmentsPerTick);
        const f32 frac = std::clamp(static_cast<f32>(segments) / static_cast<f32>(max_seg), kBreathMinFrac, 1.0f);
        const Vec3 tip{
            ctx.origin.x + (ctx.target.x - ctx.origin.x) * frac,
            ctx.origin.y + (ctx.target.y - ctx.origin.y) * frac,
            ctx.origin.z + (ctx.target.z - ctx.origin.z) * frac,
        };
        const std::array<PsxVertex, kPsxQuadVertexCount> beam{{
            {.position = {ctx.origin.x, ctx.origin.y - kBreathBaseHalf, ctx.origin.z},
             .r = program.tint_r,
             .g = program.tint_g,
             .b = program.tint_b,
             .a = kFullAlpha},
            {.position = {ctx.origin.x, ctx.origin.y + kBreathBaseHalf, ctx.origin.z},
             .r = program.tint_r,
             .g = program.tint_g,
             .b = program.tint_b,
             .a = kFullAlpha},
            {.position = {tip.x, tip.y - kBreathTipHalf, tip.z},
             .r = kBrightChannel,
             .g = program.tint_g,
             .b = program.tint_b,
             .a = kFullAlpha},
            {.position = {tip.x, tip.y + kBreathTipHalf, tip.z},
             .r = kBrightChannel,
             .g = program.tint_g,
             .b = program.tint_b,
             .a = kFullAlpha},
        }};
        ctx.prim_emitter->EmitPolyG4(beam, kOtOverBattlers, kLayerOverBattlers, true, PsxAbrMode::Additive, true);
        if (ctx.whelp_stream.task_signal == 1u) {
            ctx.prim_emitter->EmitSprt(tip, {kBreathPuffSize, kBreathPuffSize}, {0.0f, 0.0f}, {1.0f, 1.0f},
                                       SpellTextureId(program.magic_id), kOtForeground, kLayerForeground,
                                       program.tint_r, program.tint_g, program.tint_b, true, PsxAbrMode::Additive,
                                       true);
        }
    }

    FinalizeImpactAndEnd(program, ctx, result);
    return result;
}

BMagicStepResult BMagicStepDragonTransform(const BMagicProgram& program, BMagicContext& ctx) {
    BMagicStepResult result{};
    if (ctx.finished) {
        result.finished = true;
        return result;
    }

    ++ctx.tick;
    ApplySharedFadeAndCamera(program, ctx, result);

    if (ctx.prim_emitter != nullptr) {
        // Kaiser / Tiamat / Whelp transformation light pillar + archive texture flash.
        const u64 archive_tex = kDragonShiftTexId + static_cast<u64>(ctx.dragon_form);
        const std::array<PsxVertex, kPsxQuadVertexCount> pillar{{
            {.position = {ctx.origin.x - kDragonPillarHalf, ctx.origin.y, ctx.origin.z},
             .uv = {0.0f, 0.0f},
             .r = program.tint_r,
             .g = program.tint_g,
             .b = program.tint_b,
             .a = kFullAlpha},
            {.position = {ctx.origin.x + kDragonPillarHalf, ctx.origin.y, ctx.origin.z},
             .uv = {1.0f, 0.0f},
             .r = program.tint_r,
             .g = program.tint_g,
             .b = program.tint_b,
             .a = kFullAlpha},
            {.position = {ctx.origin.x - kDragonPillarHalf, ctx.origin.y + kDragonPillarHeight, ctx.origin.z},
             .uv = {0.0f, 1.0f},
             .r = kBrightChannel,
             .g = kBrightChannel,
             .b = kBrightChannel,
             .a = kFullAlpha},
            {.position = {ctx.origin.x + kDragonPillarHalf, ctx.origin.y + kDragonPillarHeight, ctx.origin.z},
             .uv = {1.0f, 1.0f},
             .r = kBrightChannel,
             .g = kBrightChannel,
             .b = kBrightChannel,
             .a = kFullAlpha},
        }};
        ctx.prim_emitter->EmitPolyFt4(pillar, archive_tex, kOtForeground, kLayerForeground, true, program.abr, true);
        EmitRingBurst(program, ctx, *ctx.prim_emitter);
    }

    FinalizeImpactAndEnd(program, ctx, result);
    return result;
}

BMagicStepResult BMagicStepBossSignature(const BMagicProgram& program, BMagicContext& ctx) {
    BMagicStepResult result{};
    if (ctx.finished) {
        result.finished = true;
        return result;
    }

    ++ctx.tick;
    ApplySharedFadeAndCamera(program, ctx, result);

    if (ctx.prim_emitter != nullptr) {
        EmitRingBurst(program, ctx, *ctx.prim_emitter);
        EmitScreenWave(program, ctx, *ctx.prim_emitter);
        EmitTexturedAura(program, ctx, *ctx.prim_emitter, kLayerForeground, kOtForeground);
    }

    FinalizeImpactAndEnd(program, ctx, result);
    return result;
}

} // namespace bof3::story::spells
