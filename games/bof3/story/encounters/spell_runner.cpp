// [bof3:bmagic.runner] Battle magic lifecycle runner (default, whelp breath, dragon shift, boss signature)
// and Act 1 2D compatibility runner (ChildhoodSpells).
// Source: bof3-decomp src/overlays/bmagic/shared/
#include <bof3/systems/core/dispatch_table.hpp>

#include "spells_internal.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>

namespace bof3::story::spells::detail {

namespace {

constexpr u32 kFadeFlagActive = 1u;
constexpr f32 kBreathBaseHalf = 0.10f;
constexpr f32 kBreathTipHalf = 0.28f;
constexpr f32 kBreathMinFrac = 0.12f;
constexpr f32 kBreathPuffSize = 0.42f;
constexpr f32 kDragonPillarHalf = 0.55f;
constexpr f32 kDragonPillarHeight = 2.2f;
constexpr u16 kMaxFadeTick = 0xFFu;

} // namespace

void AdvanceBeatIndex(const SpellProgram& program, SpellState& ctx) noexcept {
    if (program.beat_count == 0u) {
        ctx.beat_index = 0u;
        return;
    }
    const usize count = std::min<usize>(program.beat_count, kSpellMaxBeats);
    for (usize i = 0u; i < count; ++i) {
        if (ctx.tick < program.beats[i].end_tick) {
            ctx.beat_index = static_cast<u8>(i);
            return;
        }
    }
    ctx.beat_index = static_cast<u8>(count - 1u);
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
        const u16 swing_ticks =
            program.camera_swing_ticks != 0u ? static_cast<u16>(program.camera_swing_ticks) : program.total_ticks;
        if (ctx.tick <= swing_ticks) {
            const i16 swing =
                (ctx.tick & 1u) != 0u ? kSpellCameraShakeDelta : static_cast<i16>(-kSpellCameraShakeDelta);
            ctx.camera_pitch = static_cast<i16>(kDefaultSpellCameraPitch + swing);
            ctx.camera_swing_elapsed = static_cast<u8>(std::min<u16>(ctx.tick, kMaxFadeTick));
            result.camera_shook = true;
        } else {
            ctx.camera_pitch = kDefaultSpellCameraPitch;
            ctx.camera_settle_elapsed =
                static_cast<u8>(std::min<u16>(static_cast<u16>(ctx.tick - swing_ticks), program.camera_settle_ticks));
        }
    }
}

void FinalizeImpactAndEnd(const SpellProgram& program, SpellState& ctx, SpellStepResult& result) {
    if (!ctx.impact_fired && ctx.tick >= program.impact_tick) {
        ctx.impact_fired = true;
        result.impact_now = true;
    }

    const u8 wave_count = program.hit_wave_count == 0u
                              ? u8{1u}
                              : std::min<u8>(program.hit_wave_count, static_cast<u8>(kSpellMaxHitWaves));
    for (u8 i = 0u; i < wave_count; ++i) {
        const u16 wave_tick = program.hit_ticks[i] == 0u ? program.impact_tick : program.hit_ticks[i];
        if (ctx.tick == wave_tick) {
            result.hit_wave_now = true;
            result.hit_wave_index = i;
            ctx.hit_wave_index = i;
        }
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

} // namespace bof3::story::spells::detail

namespace bof3::story::spells {

namespace {

using detail::AdvanceBeatIndex;
using detail::ApplySharedFadeAndCamera;
using detail::EmitRingBurst;
using detail::EmitScreenWave;
using detail::EmitTexturedAura;
using detail::kBreathBaseHalf;
using detail::kBreathMinFrac;
using detail::kBreathPuffSize;
using detail::kBreathTipHalf;
using detail::kBrightChannel;
using detail::kDragonPillarHalf;
using detail::kDragonPillarHeight;
using detail::kDragonShiftTexId;
using detail::kLayerForeground;
using detail::kLayerOverBattlers;
using detail::kOtForeground;
using detail::kOtOverBattlers;
using detail::MakeVert;
using detail::SpellTextureId;

// --- Act 1 2D Battle Magic Compatibility Runner (used by render/scene/battle.cpp & story_test.cpp) ---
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
constexpr i16 kWhelpBaseHalfHeight = 6;
constexpr i16 kWhelpTipHalfHeight = 14;
constexpr i32 kRingSegmentCount = 4;
constexpr u8 kHealTexMaxUv = 31u;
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

void EmitAct1SpellPrimitives(ChildhoodSpellState& state, const ChildhoodSpellDesc& desc, PsxPrimEmitter& emitter) {
    if (desc.is_whelp_breath) {
        if (state.whelp_stream.step == 0u) state.whelp_stream = WhelpBreath{}.Grow(state.whelp_stream);
        const i32 segments = std::max<i32>(1, static_cast<i32>(state.whelp_stream.segments));
        const i32 max_seg = static_cast<i32>(WhelpBreath::kDefaultGrowthTicks * WhelpBreath::kDefaultSegmentsPerTick);
        const f32 frac = std::clamp(static_cast<f32>(segments) / static_cast<f32>(max_seg), 0.1f, 1.0f);
        const auto tip_x =
            static_cast<i16>(state.origin_x + static_cast<i16>((state.target_x - state.origin_x) * frac));
        const auto tip_y =
            static_cast<i16>(state.origin_y + static_cast<i16>((state.target_y - state.origin_y) * frac));
        emitter.EmitPolyG4(
            {state.origin_x, static_cast<i16>(state.origin_y - kWhelpBaseHalfHeight), kFullChannel, kMidChannel,
             kDimChannel},
            {state.origin_x, static_cast<i16>(state.origin_y + kWhelpBaseHalfHeight), kFullChannel, kMidChannel,
             kDimChannel},
            {tip_x, static_cast<i16>(tip_y - kWhelpTipHalfHeight), kFullChannel, kLowChannel, kDimChannel},
            {tip_x, static_cast<i16>(tip_y + kWhelpTipHalfHeight), kFullChannel, kLowChannel, kDimChannel},
            AbrMode::Additive, true, true);
        if (state.whelp_stream.task_signal == 1u) {
            emitter.EmitSprt({tip_x, tip_y, kFullChannel, kMidChannel, kLowChannel}, kWhelpPuffSize, kWhelpPuffSize,
                             kWhelpClut, AbrMode::Additive, true);
        }
        return;
    }
    if (state.magic_id == Id(SpellId::Jolt)) {
        emitter.EmitPolyG4({static_cast<i16>(state.target_x - kAct1BoltHalfWidth), kAct1BoltTopY, kFullChannel,
                            kFullChannel, kMidChannel},
                           {static_cast<i16>(state.target_x + kAct1BoltHalfWidth), kAct1BoltTopY, kFullChannel,
                            kFullChannel, kMidChannel},
                           {static_cast<i16>(state.target_x - kAct1BoltHalfWidth), state.target_y, kMidChannel,
                            kFullChannel, kFullChannel},
                           {static_cast<i16>(state.target_x + kAct1BoltHalfWidth), state.target_y, kMidChannel,
                            kFullChannel, kFullChannel},
                           AbrMode::Additive, true, true);
        return;
    }
    const bool is_ring = state.magic_id == Id(SpellId::Flare) || state.magic_id == Id(SpellId::Ebonfire) ||
                         state.magic_id == Id(SpellId::SnapWave);
    if (is_ring) {
        const u8 r = state.magic_id == Id(SpellId::Ebonfire) ? kMidChannel : kFullChannel;
        const u8 g = state.magic_id == Id(SpellId::Flare) ? kLowChannel : kDimChannel;
        const u8 b = state.magic_id == Id(SpellId::Ebonfire) ? kFullChannel : kDimChannel;
        const auto radius = static_cast<i16>(kAct1RingBaseRadius + static_cast<i16>(state.tick) * kRingStepRadius);
        for (i32 i = 0; i < kRingSegmentCount; ++i) {
            const f32 a0 = (static_cast<f32>(i) / static_cast<f32>(kRingSegmentCount)) * 2.0f * kAct1Pi;
            const f32 a1 = (static_cast<f32>(i + 1) / static_cast<f32>(kRingSegmentCount)) * 2.0f * kAct1Pi;
            emitter.EmitPolyG3({state.target_x, state.target_y, r, g, b},
                               {static_cast<i16>(state.target_x + static_cast<i16>(std::cos(a0) * radius)),
                                static_cast<i16>(state.target_y + static_cast<i16>(std::sin(a0) * radius)), r, g, b},
                               {static_cast<i16>(state.target_x + static_cast<i16>(std::cos(a1) * radius)),
                                static_cast<i16>(state.target_y + static_cast<i16>(std::sin(a1) * radius)), r, g, b},
                               desc.blend_mode, true, true);
        }
        return;
    }
    const bool is_heal = state.magic_id == Id(SpellId::Heal) || state.magic_id == Id(SpellId::Vitalize) ||
                         state.magic_id == Id(SpellId::Purify) || state.magic_id == Id(SpellId::Revive);
    const u8 r = is_heal ? kLowChannel : kMidChannel;
    const u8 g = is_heal ? kFullChannel : kMidChannel;
    const u8 b = is_heal ? kMidChannel : kFullChannel;
    const i16 x0 = static_cast<i16>(state.target_x - kHealQuadHalf);
    const i16 x1 = static_cast<i16>(state.target_x + kHealQuadHalf);
    const i16 y0 = static_cast<i16>(state.target_y - kHealQuadHalf);
    const i16 y1 = static_cast<i16>(state.target_y + kHealQuadHalf);
    emitter.EmitPolyFt4({x0, y0, r, g, b, 0u, 0u}, {x1, y0, r, g, b, kHealTexMaxUv, 0u},
                        {x0, y1, r, g, b, 0u, kHealTexMaxUv}, {x1, y1, r, g, b, kHealTexMaxUv, kHealTexMaxUv},
                        kDefaultTpage, kDefaultClut, desc.blend_mode, true, true);
}

[[nodiscard]] bool TryDispatchBeat(const SpellProgram& program, SpellState& ctx, SpellStepResult& result) noexcept {
    if (program.beat_count == 0u) return false;
    return bof3::DispatchByteFrom(program.step_handlers, static_cast<usize>(program.step_table_offset),
                                  static_cast<usize>(ctx.beat_index), program, ctx, result);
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
    AdvanceBeatIndex(program, ctx);
    ApplySharedFadeAndCamera(program, ctx, result);
    ctx.split_ui_flash_active = false;

    if (ctx.prim_emitter != nullptr) {
        const bool dispatched = TryDispatchBeat(program, ctx, result);
        if (!dispatched) {
            detail::EmitPatternForTick(program, ctx, result);
        }
    }

    detail::FinalizeImpactAndEnd(program, ctx, result);
    return result;
}

SpellStepResult StepWhelpBreath(const SpellProgram& program, SpellState& ctx) {
    SpellStepResult result{};
    if (ctx.finished) {
        result.finished = true;
        return result;
    }
    ++ctx.tick;
    AdvanceBeatIndex(program, ctx);
    ApplySharedFadeAndCamera(program, ctx, result);

    if (ctx.whelp_stream.step == 0u) ctx.whelp_stream = WhelpBreath{}.Grow(ctx.whelp_stream);

    if (ctx.prim_emitter != nullptr) {
        const i32 segments = std::max<i32>(1, static_cast<i32>(ctx.whelp_stream.segments));
        const i32 max_seg = static_cast<i32>(WhelpBreath::kDefaultGrowthTicks * WhelpBreath::kDefaultSegmentsPerTick);
        const f32 frac = std::clamp(static_cast<f32>(segments) / static_cast<f32>(max_seg), kBreathMinFrac, 1.0f);
        const Vec3 tip{ctx.origin.x + (ctx.target.x - ctx.origin.x) * frac,
                       ctx.origin.y + (ctx.target.y - ctx.origin.y) * frac,
                       ctx.origin.z + (ctx.target.z - ctx.origin.z) * frac};
        const std::array<PsxVertex, kPsxQuadVertexCount> beam{{
            MakeVert({ctx.origin.x, ctx.origin.y - kBreathBaseHalf, ctx.origin.z}, program.tint_r, program.tint_g,
                     program.tint_b),
            MakeVert({ctx.origin.x, ctx.origin.y + kBreathBaseHalf, ctx.origin.z}, program.tint_r, program.tint_g,
                     program.tint_b),
            MakeVert({tip.x, tip.y - kBreathTipHalf, tip.z}, kBrightChannel, program.tint_g, program.tint_b),
            MakeVert({tip.x, tip.y + kBreathTipHalf, tip.z}, kBrightChannel, program.tint_g, program.tint_b),
        }};
        ctx.prim_emitter->EmitPolyG4(beam, kOtOverBattlers, kLayerOverBattlers, true, PsxAbrMode::Additive, true);
        if (ctx.whelp_stream.task_signal == 1u) {
            ctx.prim_emitter->EmitSprt(tip, {kBreathPuffSize, kBreathPuffSize}, {0.0f, 0.0f}, {1.0f, 1.0f},
                                       SpellTextureId(program.magic_id), kOtForeground, kLayerForeground,
                                       program.tint_r, program.tint_g, program.tint_b, true, PsxAbrMode::Additive,
                                       true);
        }
        const bool dispatched = TryDispatchBeat(program, ctx, result);
        if (!dispatched) {
            // The whelp beam itself is the primary visual; keep the pattern fade for the tail beat.
            if (program.beat_count > 0u && ctx.beat_index >= program.beat_count) {
                detail::EmitPatternForTick(program, ctx, result);
            }
        }
    }

    detail::FinalizeImpactAndEnd(program, ctx, result);
    return result;
}

SpellStepResult StepDragonTransform(const SpellProgram& program, SpellState& ctx) {
    SpellStepResult result{};
    if (ctx.finished) {
        result.finished = true;
        return result;
    }
    ++ctx.tick;
    AdvanceBeatIndex(program, ctx);
    ApplySharedFadeAndCamera(program, ctx, result);

    if (ctx.prim_emitter != nullptr) {
        const u64 archive_tex = kDragonShiftTexId + static_cast<u64>(Id(ctx.dragon_form));
        const std::array<PsxVertex, kPsxQuadVertexCount> pillar{{
            MakeVert({ctx.origin.x - kDragonPillarHalf, ctx.origin.y, ctx.origin.z}, program.tint_r, program.tint_g,
                     program.tint_b, {0.0f, 0.0f}),
            MakeVert({ctx.origin.x + kDragonPillarHalf, ctx.origin.y, ctx.origin.z}, program.tint_r, program.tint_g,
                     program.tint_b, {1.0f, 0.0f}),
            MakeVert({ctx.origin.x - kDragonPillarHalf, ctx.origin.y + kDragonPillarHeight, ctx.origin.z},
                     kBrightChannel, kBrightChannel, kBrightChannel, {0.0f, 1.0f}),
            MakeVert({ctx.origin.x + kDragonPillarHalf, ctx.origin.y + kDragonPillarHeight, ctx.origin.z},
                     kBrightChannel, kBrightChannel, kBrightChannel, {1.0f, 1.0f}),
        }};
        ctx.prim_emitter->EmitPolyFt4(pillar, archive_tex, kOtForeground, kLayerForeground, true, program.abr, true);
        const bool dispatched = TryDispatchBeat(program, ctx, result);
        if (!dispatched) {
            detail::EmitPatternForTick(program, ctx, result);
        }
    }

    detail::FinalizeImpactAndEnd(program, ctx, result);
    return result;
}

SpellStepResult StepBossSignature(const SpellProgram& program, SpellState& ctx) {
    SpellStepResult result{};
    if (ctx.finished) {
        result.finished = true;
        return result;
    }
    ++ctx.tick;
    AdvanceBeatIndex(program, ctx);
    ApplySharedFadeAndCamera(program, ctx, result);
    ctx.split_ui_flash_active = false;

    if (ctx.prim_emitter != nullptr) {
        EmitRingBurst(program, ctx, *ctx.prim_emitter);
        EmitScreenWave(program, ctx, *ctx.prim_emitter);
        EmitTexturedAura(program, ctx, *ctx.prim_emitter, kLayerForeground, kOtForeground);
        const bool dispatched = TryDispatchBeat(program, ctx, result);
        if (!dispatched) {
            // Boss choreography layers the signature ring, wave and aura above; fall back to
            // emitting the flash pattern when no offset beat handler accepted the tick.
            if (program.split_ui_additive_flash) {
                detail::EmitPatternForTick(program, ctx, result);
            }
        }
    }

    detail::FinalizeImpactAndEnd(program, ctx, result);
    return result;
}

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
    state = ChildhoodSpellState{.magic_id = magic_id,
                                .origin_x = origin_x,
                                .origin_y = origin_y,
                                .target_x = target_x,
                                .target_y = target_y,
                                .fade_count = BMagicRules::kPaletteFadeFrames};
}

bool ChildhoodSpells::StepTick(ChildhoodSpellState& state, PsxPrimEmitter& emitter) {
    if (state.finished) return false;
    const ChildhoodSpellDesc desc =
        Find(state.magic_id)
            .value_or(ChildhoodSpellDesc{state.magic_id, "magic_generic", 24u, 12u, AbrMode::Additive, false, false});

    ++state.tick;
    if (desc.emits_palette_fade && state.fade_mode == 0u) {
        const BMagicPaletteFadeStep step =
            BMagicRules::StepPaletteFade(BMagicPaletteFadeDirection::Brighten, state.fade_count, state.fade_mode);
        emitter.EmitPaletteAllocFade(kDefaultClut, step.delta, BMagicRules::kPaletteFadeFrames);
    }

    EmitAct1SpellPrimitives(state, desc, emitter);

    bool impact_now = false;
    if (!state.impact_fired && state.tick >= desc.impact_tick) {
        state.impact_fired = true;
        impact_now = true;
    }
    if (state.tick >= desc.total_ticks) state.finished = true;
    return impact_now;
}

} // namespace bof3::story::spells
