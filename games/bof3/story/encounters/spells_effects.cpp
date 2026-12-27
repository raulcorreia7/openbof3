// [bof3:bmagic.shared] Shared battle magic effect tick helpers.
// Source: bof3-decomp src/overlays/bmagic/shared/
#include <bof3/story/encounters/spells.hpp>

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

void EmitRingBurst(const SpellProgram& program, const SpellState& ctx, ::bof3::story::PsxPrimEmitter& emitter) {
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

void EmitBoltBeam(const SpellProgram& program, const SpellState& ctx, ::bof3::story::PsxPrimEmitter& emitter) {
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

void EmitFlameColumn(const SpellProgram& program, const SpellState& ctx, ::bof3::story::PsxPrimEmitter& emitter) {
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

void EmitTexturedAura(const SpellProgram& program, const SpellState& ctx, ::bof3::story::PsxPrimEmitter& emitter,
                      u32 layer, i32 ot_z) {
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

void EmitStarFan(const SpellProgram& program, const SpellState& ctx, ::bof3::story::PsxPrimEmitter& emitter) {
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

void EmitTrailArc(const SpellProgram& program, const SpellState& ctx, ::bof3::story::PsxPrimEmitter& emitter) {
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

void EmitScreenWave(const SpellProgram& program, const SpellState& ctx, ::bof3::story::PsxPrimEmitter& emitter) {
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

void ApplySharedFadeAndCamera(const SpellProgram& program, SpellState& ctx, SpellStepResult& result) {
    if (program.has_palette_fade && ctx.prim_emitter != nullptr && ctx.fade_mode == 0u) {
        const BMagicPaletteFadeStep step =
            BMagicRules::StepPaletteFade(BMagicPaletteFadeDirection::Brighten, ctx.fade_count, ctx.fade_mode);
        if (ctx.active_fade_slot != ::bof3::story::PsxPrimEmitter::kInvalidFadeSlot) {
            ctx.prim_emitter->FreePaletteFade(ctx.active_fade_slot);
        }
        ctx.active_fade_slot = ctx.prim_emitter->AllocPaletteFade(
            static_cast<u64>(program.magic_id), static_cast<i32>(step.delta), static_cast<i32>(step.delta),
            static_cast<i32>(step.delta), kFadeFlagActive);
        result.palette_faded = ctx.active_fade_slot != ::bof3::story::PsxPrimEmitter::kInvalidFadeSlot;
    }

    if (program.has_camera_shake) {
        if (ctx.tick < program.total_ticks) {
            ctx.camera_pitch = static_cast<i16>(
                ctx.camera_pitch + ((ctx.tick & 1u) != 0u ? kSpellCameraShakeDelta : -kSpellCameraShakeDelta));
            result.camera_shook = true;
        } else {
            ctx.camera_pitch = kDefaultSpellCameraPitch;
        }
    }
}

void FinalizeImpactAndEnd(const SpellProgram& program, SpellState& ctx, SpellStepResult& result) {
    if (!ctx.impact_fired && ctx.tick >= program.impact_tick) {
        ctx.impact_fired = true;
        result.impact_now = true;
    }
    if (ctx.tick >= program.total_ticks) {
        ctx.finished = true;
        result.finished = true;
        if (ctx.prim_emitter != nullptr && ctx.active_fade_slot != ::bof3::story::PsxPrimEmitter::kInvalidFadeSlot) {
            ctx.prim_emitter->FreePaletteFade(ctx.active_fade_slot);
            ctx.active_fade_slot = ::bof3::story::PsxPrimEmitter::kInvalidFadeSlot;
        }
        if (program.has_camera_shake) {
            ctx.camera_pitch = kDefaultSpellCameraPitch;
        }
    }
}

} // namespace

void BeginSpell(SpellState& ctx, const SpellProgram& program, Vec3 origin, Vec3 target,
                ::bof3::story::PsxPrimEmitter* emitter) noexcept {
    ctx = SpellState{};
    ctx.magic_id = program.magic_id;
    ctx.origin = origin;
    ctx.target = target;
    ctx.camera_pitch = kDefaultSpellCameraPitch;
    ctx.fade_count = BMagicRules::kPaletteFadeFrames;
    ctx.prim_emitter = emitter;
}

SpellStepResult StepDefaultSpell(const SpellProgram& program, SpellState& ctx) {
    SpellStepResult result{};
    if (ctx.finished) {
        result.finished = true;
        return result;
    }

    ++ctx.tick;
    ApplySharedFadeAndCamera(program, ctx, result);

    if (ctx.prim_emitter != nullptr) {
        switch (program.pattern) {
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
    }

    FinalizeImpactAndEnd(program, ctx, result);
    return result;
}

SpellStepResult StepWhelpBreath(const SpellProgram& program, SpellState& ctx) {
    SpellStepResult result{};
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

SpellStepResult StepDragonTransform(const SpellProgram& program, SpellState& ctx) {
    SpellStepResult result{};
    if (ctx.finished) {
        result.finished = true;
        return result;
    }

    ++ctx.tick;
    ApplySharedFadeAndCamera(program, ctx, result);

    if (ctx.prim_emitter != nullptr) {
        // Kaiser / Tiamat / Whelp transformation light pillar + archive texture flash.
        const u64 archive_tex = kDragonShiftTexId + static_cast<u64>(Id(ctx.dragon_form));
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

SpellStepResult StepBossSignature(const SpellProgram& program, SpellState& ctx) {
    SpellStepResult result{};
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

// --- Act 1 2D Battle Magic Runner ---
namespace bof3::story::spells {
namespace {

constexpr f32 kAct1Pi = std::numbers::pi_v<f32>;
constexpr u16 kDefaultTpage = 0x0010u;
constexpr u16 kDefaultClut = 0x0100u;
constexpr u16 kWhelpClut = 0x0120u;
constexpr u16 kWhelpPuffSize = 24u;
constexpr i16 kAct1RingBaseRadius = 14;
constexpr i16 kRingStepRadius = 3;
constexpr i16 kAct1BoltHalfWidth = 6;
constexpr i16 kAct1BoltTopY = 16;
constexpr i16 kHealQuadHalf = 18;
constexpr u8 kFullChannel = 255u;
constexpr u8 kMidChannel = 160u;
constexpr u8 kLowChannel = 64u;
constexpr u8 kDimChannel = 32u;

constexpr auto kAct1Spells = std::to_array<ChildhoodSpellDesc>({
    {Id(SpellId::Flare), "magic001_flare", 32u, 16u, AbrMode::Additive, true, false},
    {Id(SpellId::Frost), "magic002_frost", 30u, 15u, AbrMode::Additive, false, false},
    {Id(SpellId::Jolt), "magic003_jolt", 28u, 12u, AbrMode::Additive, true, false},
    {Id(SpellId::ElementStrike), "magic004_element_strike", 26u, 13u, AbrMode::Additive, false, false},
    {Id(SpellId::Heal), "magic006_heal", 28u, 14u, AbrMode::Average, true, false},
    {Id(SpellId::Vitalize), "magic008_vitalize", 34u, 18u, AbrMode::Average, true, false},
    {Id(SpellId::Chlorine), "magic009_chlorine", 30u, 15u, AbrMode::Subtractive, false, false},
    {Id(SpellId::Purify), "magic010_purify", 24u, 12u, AbrMode::Average, false, false},
    {Id(SpellId::Buff), "magic012_buff", 32u, 16u, AbrMode::Additive, true, false},
    {Id(SpellId::SnapWave), "magic013_snap_wave", 26u, 13u, AbrMode::Additive, false, false},
    {Id(SpellId::Revive), "magic015_revive", 36u, 20u, AbrMode::Additive, true, false},
    {Id(SpellId::Ebonfire), "magic017_ebonfire", 34u, 17u, AbrMode::Subtractive, true, false},
    {Id(SpellId::WhelpBreath), "magic020_whelp_breath", 48u, 24u, AbrMode::Additive, true, true},
    {Id(SpellId::Protect), "magic021_protect", 28u, 14u, AbrMode::QuarterAdd, false, false},
});

void EmitWhelpBreathPrimitives(ChildhoodSpellState& state, PsxPrimEmitter& emitter) {
    const WhelpBreath breath{};
    if (state.whelp_stream.step == 0u) {
        state.whelp_stream = breath.Grow(state.whelp_stream);
    }
    const i32 segments = std::max<i32>(1, static_cast<i32>(state.whelp_stream.segments));
    const i32 max_seg = static_cast<i32>(WhelpBreath::kDefaultGrowthTicks * WhelpBreath::kDefaultSegmentsPerTick);
    const f32 frac = std::clamp(static_cast<f32>(segments) / static_cast<f32>(max_seg), 0.1f, 1.0f);
    const auto tip_x = static_cast<i16>(state.origin_x + static_cast<i16>((state.target_x - state.origin_x) * frac));
    const auto tip_y = static_cast<i16>(state.origin_y + static_cast<i16>((state.target_y - state.origin_y) * frac));

    // Fire stream beam (POLY_G4 with additive ABR and 2x Gouraud).
    const PsxVertex2D v0{state.origin_x, static_cast<i16>(state.origin_y - 6), kFullChannel, kMidChannel, kDimChannel};
    const PsxVertex2D v1{state.origin_x, static_cast<i16>(state.origin_y + 6), kFullChannel, kMidChannel, kDimChannel};
    const PsxVertex2D v2{tip_x, static_cast<i16>(tip_y - 14), kFullChannel, kLowChannel, kDimChannel};
    const PsxVertex2D v3{tip_x, static_cast<i16>(tip_y + 14), kFullChannel, kLowChannel, kDimChannel};
    emitter.EmitPolyG4(v0, v1, v2, v3, AbrMode::Additive, true, true);

    // Impact fire puff sprite once stream reaches target.
    if (state.whelp_stream.task_signal == 1u) {
        emitter.EmitSprt(PsxVertex2D{tip_x, tip_y, kFullChannel, kMidChannel, kLowChannel}, kWhelpPuffSize,
                         kWhelpPuffSize, kWhelpClut, AbrMode::Additive, true);
    }
}

void EmitRingPrimitives(const ChildhoodSpellState& state, AbrMode abr, u8 r, u8 g, u8 b, PsxPrimEmitter& emitter) {
    const auto radius = static_cast<i16>(kAct1RingBaseRadius + static_cast<i16>(state.tick) * kRingStepRadius);
    constexpr i32 kWedges = 4;
    for (i32 i = 0; i < kWedges; ++i) {
        const f32 a0 = (static_cast<f32>(i) / static_cast<f32>(kWedges)) * 2.0f * kAct1Pi;
        const f32 a1 = (static_cast<f32>(i + 1) / static_cast<f32>(kWedges)) * 2.0f * kAct1Pi;
        const PsxVertex2D center{state.target_x, state.target_y, r, g, b};
        const PsxVertex2D p0{static_cast<i16>(state.target_x + static_cast<i16>(std::cos(a0) * radius)),
                             static_cast<i16>(state.target_y + static_cast<i16>(std::sin(a0) * radius)), r, g, b};
        const PsxVertex2D p1{static_cast<i16>(state.target_x + static_cast<i16>(std::cos(a1) * radius)),
                             static_cast<i16>(state.target_y + static_cast<i16>(std::sin(a1) * radius)), r, g, b};
        emitter.EmitPolyG3(center, p0, p1, abr, true, true);
    }
}

void EmitBoltPrimitives(const ChildhoodSpellState& state, PsxPrimEmitter& emitter) {
    const PsxVertex2D v0{static_cast<i16>(state.target_x - kAct1BoltHalfWidth), kAct1BoltTopY, kFullChannel,
                         kFullChannel, kMidChannel};
    const PsxVertex2D v1{static_cast<i16>(state.target_x + kAct1BoltHalfWidth), kAct1BoltTopY, kFullChannel,
                         kFullChannel, kMidChannel};
    const PsxVertex2D v2{static_cast<i16>(state.target_x - kAct1BoltHalfWidth), state.target_y, kMidChannel,
                         kFullChannel, kFullChannel};
    const PsxVertex2D v3{static_cast<i16>(state.target_x + kAct1BoltHalfWidth), state.target_y, kMidChannel,
                         kFullChannel, kFullChannel};
    emitter.EmitPolyG4(v0, v1, v2, v3, AbrMode::Additive, true, true);
}

void EmitTexturedAuraPrimitives(const ChildhoodSpellState& state, AbrMode abr, u8 r, u8 g, u8 b,
                                PsxPrimEmitter& emitter) {
    const PsxVertex2D v0{static_cast<i16>(state.target_x - kHealQuadHalf),
                         static_cast<i16>(state.target_y - kHealQuadHalf),
                         r,
                         g,
                         b,
                         0u,
                         0u};
    const PsxVertex2D v1{static_cast<i16>(state.target_x + kHealQuadHalf),
                         static_cast<i16>(state.target_y - kHealQuadHalf),
                         r,
                         g,
                         b,
                         31u,
                         0u};
    const PsxVertex2D v2{static_cast<i16>(state.target_x - kHealQuadHalf),
                         static_cast<i16>(state.target_y + kHealQuadHalf),
                         r,
                         g,
                         b,
                         0u,
                         31u};
    const PsxVertex2D v3{static_cast<i16>(state.target_x + kHealQuadHalf),
                         static_cast<i16>(state.target_y + kHealQuadHalf),
                         r,
                         g,
                         b,
                         31u,
                         31u};
    emitter.EmitPolyFt4(v0, v1, v2, v3, kDefaultTpage, kDefaultClut, abr, true, true);
}

[[nodiscard]] constexpr bool IsRingSpell(u16 magic_id) noexcept {
    return magic_id == Id(SpellId::Flare) || magic_id == Id(SpellId::Ebonfire) || magic_id == Id(SpellId::SnapWave);
}

[[nodiscard]] constexpr bool IsHealSpell(u16 magic_id) noexcept {
    return magic_id == Id(SpellId::Heal) || magic_id == Id(SpellId::Vitalize) || magic_id == Id(SpellId::Purify) ||
           magic_id == Id(SpellId::Revive);
}

void EmitSpellPrimitives(ChildhoodSpellState& state, const ChildhoodSpellDesc& desc, PsxPrimEmitter& emitter) {
    if (desc.is_whelp_breath) {
        EmitWhelpBreathPrimitives(state, emitter);
        return;
    }
    if (state.magic_id == Id(SpellId::Jolt)) {
        EmitBoltPrimitives(state, emitter);
        return;
    }
    if (IsRingSpell(state.magic_id)) {
        const u8 r = state.magic_id == Id(SpellId::Ebonfire) ? kMidChannel : kFullChannel;
        const u8 g = state.magic_id == Id(SpellId::Flare) ? kLowChannel : kDimChannel;
        const u8 b = state.magic_id == Id(SpellId::Ebonfire) ? kFullChannel : kDimChannel;
        EmitRingPrimitives(state, desc.blend_mode, r, g, b, emitter);
        return;
    }
    const bool is_heal = IsHealSpell(state.magic_id);
    const u8 r = is_heal ? kLowChannel : kMidChannel;
    const u8 g = is_heal ? kFullChannel : kMidChannel;
    const u8 b = is_heal ? kMidChannel : kFullChannel;
    EmitTexturedAuraPrimitives(state, desc.blend_mode, r, g, b, emitter);
}

} // namespace

std::optional<ChildhoodSpellDesc> ChildhoodSpells::Find(u16 magic_id) noexcept {
    for (const ChildhoodSpellDesc& desc : kAct1Spells) {
        if (desc.magic_id == magic_id) return desc;
    }
    return std::nullopt;
}

std::span<const ChildhoodSpellDesc> ChildhoodSpells::AllSpells() noexcept {
    return kAct1Spells;
}

void ChildhoodSpells::Begin(ChildhoodSpellState& state, u16 magic_id, i16 origin_x, i16 origin_y, i16 target_x,
                            i16 target_y) noexcept {
    state = ChildhoodSpellState{};
    state.magic_id = magic_id;
    state.origin_x = origin_x;
    state.origin_y = origin_y;
    state.target_x = target_x;
    state.target_y = target_y;
    state.fade_count = BMagicRules::kPaletteFadeFrames;
}

bool ChildhoodSpells::StepTick(ChildhoodSpellState& state, PsxPrimEmitter& emitter) {
    if (state.finished) return false;
    const std::optional<ChildhoodSpellDesc> desc_opt = Find(state.magic_id);
    const ChildhoodSpellDesc desc = desc_opt.value_or(
        ChildhoodSpellDesc{state.magic_id, "magic_generic", 24u, 12u, AbrMode::Additive, false, false});

    ++state.tick;
    if (desc.emits_palette_fade && state.fade_mode == 0u) {
        const BMagicPaletteFadeStep step =
            BMagicRules::StepPaletteFade(BMagicPaletteFadeDirection::Brighten, state.fade_count, state.fade_mode);
        emitter.EmitPaletteAllocFade(kDefaultClut, step.delta, BMagicRules::kPaletteFadeFrames);
    }

    EmitSpellPrimitives(state, desc, emitter);

    bool impact_now = false;
    if (!state.impact_fired && state.tick >= desc.impact_tick) {
        state.impact_fired = true;
        impact_now = true;
    }
    if (state.tick >= desc.total_ticks) {
        state.finished = true;
    }
    return impact_now;
}

} // namespace bof3::story::spells
