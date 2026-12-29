#pragma once

// [bof3:bmagic.internal] Internal 3D spell primitive emitter declarations shared by
// spell_emitters.cpp, spell_choreography.cpp, and spell_runner.cpp.

#include <bof3/story/encounters/spells.hpp>

namespace bof3::story::spells::detail {

inline constexpr u32 kLayerUiFlash = 0u;
inline constexpr u32 kLayerForeground = 1u;
inline constexpr u32 kLayerOverBattlers = 2u;
inline constexpr u32 kLayerBehindBattlers = 3u;
inline constexpr i32 kOtUiFlash = 0;
inline constexpr i32 kOtForeground = 16;
inline constexpr i32 kOtOverBattlers = 32;
inline constexpr i32 kOtBehindBattlers = 48;
inline constexpr u64 kDefaultSpellTexId = 0xB000u;
inline constexpr u64 kDragonShiftTexId = 0xD000u;
inline constexpr u8 kFullAlpha = 0xFFu;
inline constexpr u8 kBrightChannel = 240u;

[[nodiscard]] inline constexpr u64 SpellTextureId(u16 magic_id) noexcept {
    return kDefaultSpellTexId + static_cast<u64>(magic_id);
}

[[nodiscard]] inline constexpr PsxVertex MakeVert(Vec3 pos, u8 r, u8 g, u8 b, ::core::Vec2 uv = {0.0f, 0.0f}) noexcept {
    return {.position = pos, .uv = uv, .r = r, .g = g, .b = b, .a = kFullAlpha};
}

void EmitRingBurst(const SpellProgram& program, const SpellState& ctx, ::bof3::story::PsxPrimEmitter& emitter);
void EmitBoltBeam(const SpellProgram& program, const SpellState& ctx, ::bof3::story::PsxPrimEmitter& emitter);
void EmitFlameColumn(const SpellProgram& program, const SpellState& ctx, ::bof3::story::PsxPrimEmitter& emitter);
void EmitSparkleRise(const SpellProgram& program, const SpellState& ctx, ::bof3::story::PsxPrimEmitter& emitter);
void EmitBuffOrbit(const SpellProgram& program, const SpellState& ctx, ::bof3::story::PsxPrimEmitter& emitter);
void EmitTexturedAura(const SpellProgram& program, const SpellState& ctx, ::bof3::story::PsxPrimEmitter& emitter,
                      u32 layer, i32 ot_z);
void EmitStarFan(const SpellProgram& program, const SpellState& ctx, ::bof3::story::PsxPrimEmitter& emitter);
void EmitTrailArc(const SpellProgram& program, const SpellState& ctx, ::bof3::story::PsxPrimEmitter& emitter);
void EmitScreenWave(const SpellProgram& program, const SpellState& ctx, ::bof3::story::PsxPrimEmitter& emitter);
void EmitSplitUiAdditiveFlash(const SpellProgram& program, const SpellState& ctx,
                              ::bof3::story::PsxPrimEmitter& emitter);

// Emits the pattern active on the current choreography beat and flags split-UI additive flashes.
void EmitPatternForTick(const SpellProgram& program, SpellState& ctx, SpellStepResult& result);

// Shared lifecycle helpers used by all spell stepping entry points.
void ApplySharedFadeAndCamera(const SpellProgram& program, SpellState& ctx, SpellStepResult& result);
void FinalizeImpactAndEnd(const SpellProgram& program, SpellState& ctx, SpellStepResult& result);
void AdvanceBeatIndex(const SpellProgram& program, SpellState& ctx) noexcept;

} // namespace bof3::story::spells::detail
