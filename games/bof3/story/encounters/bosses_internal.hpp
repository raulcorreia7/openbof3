#pragma once

// [bof3:boss.internal] Internal boss primitive emitters and shared state-machine helpers
// used by boss_emitters.cpp, boss_handlers.cpp, and boss_handlers_adult.cpp.

#include <bof3/story/encounters/bosses.hpp>
#include <bof3/systems/core/dispatch_table.hpp>

namespace bof3::story::boss::detail {

using BossStepFn = void (*)(const BossEncounter&, BossState&);

// Shared primitive emitters (boss_emitters.cpp).
void EmitPartQuad(const BossEncounter& program, const BossState& ctx, usize part_idx, PsxPrimEmitter& emitter);
void EmitOverlayAccent(PsxPrimEmitter& emitter);
void EmitSpinningSprite(const BossState& ctx, PsxPrimEmitter& emitter);
void EmitGlowRing(const BossState& ctx, u8 challenger_variant, PsxPrimEmitter& emitter);
void EmitAmalgamWipe(const BossState& ctx, PsxPrimEmitter& emitter);
void EmitTurnCounterHud(const BossState& ctx, PsxPrimEmitter& emitter);
void EmitDropEffect(const BossState& ctx, u64 texture_key, PsxPrimEmitter& emitter);
void EmitDiveAfterimage(const BossState& ctx, PsxPrimEmitter& emitter);
void EmitMyriaLayers(const BossEncounter& program, const BossState& ctx, PsxPrimEmitter& emitter);

// Shared state-machine utilities (boss_handlers.cpp).
void SyncDependentParts(BossState& ctx, usize master_idx) noexcept;
void StepRetreatFlee(const BossEncounter& program, BossState& ctx, u16 flee_sound_id);
void StepCastOverlayLifecycle(const BossEncounter& program, BossState& ctx, u16 se_id, u8 active_script_id);
[[nodiscard]] BossEndingDecision BuildVictoryEnding(BossState& ctx, u8 result_flags, bool set_sub_step, u8 sub_step,
                                                    bool set_script_var0, u8 script_var0, bool set_bgm = false,
                                                    u8 bgm_id = 0u, bool bgm_before_exit = false,
                                                    bool set_no_bgm = false, bool send_party_pose = false) noexcept;

} // namespace bof3::story::boss::detail
