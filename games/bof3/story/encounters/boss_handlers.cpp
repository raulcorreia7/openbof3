// [bof3:boss.shared] Shared boss encounter lifecycle runner, 8 bespoke boss overrides (BOSS001..BOSS055),
// and prologue Gary & Mogu compatibility controller.
// Source: bof3-decomp src/overlays/boss/boss001/13/ .. boss055/16/, src/overlays/boss/shared/
#include "bosses_internal.hpp"

#include <algorithm>

namespace bof3::story::boss {
namespace {

constexpr f64 kRetreatHpThreshold = 0.25;
constexpr i32 kDefaultPartMaxHp = 1000;
constexpr u8 kSpinTimerIncrementMask = 7u;
constexpr u8 kDefeatStepHumanForm = 4u;
constexpr u8 kMikbaHumanScriptId = 8u;
constexpr u8 kPartSlotCore = 2u;
constexpr u8 kPartSlotOverlay = 3u;
constexpr usize kGaryMoguScriptCount = kGaryMogu.gary_charred_scripts.size();

void ApplyCharredActorState(GaryMoguActorState& actor, i32 sampled_height,
                            const std::array<u8, kGaryMoguScriptCount>& charred_scripts, u8 script_id) noexcept {
    actor.pos_y_fixed += kGaryMogu.coord_half;
    actor.pos_z_int = sampled_height;
    actor.scene_record = kGaryMogu.charred_scene_record;
    actor.active_scripts = charred_scripts;
    actor.mirror = false;
    actor.script_id = script_id;
    actor.charred = true;
    actor.collapse_step = 2u;
}

} // namespace

f64 BossHpRatio(const BossEncounter& program, const BossState& ctx) noexcept {
    i64 total_hp = 0;
    i64 total_max = 0;
    const usize count = std::min<usize>(ctx.part_count, kMaxBossParts);
    for (usize i = 0u; i < count; ++i) {
        if (!program.parts[i].targetable) continue;
        total_hp += std::max<i32>(0, ctx.parts[i].hp);
        total_max += std::max<i32>(1, ctx.parts[i].max_hp);
    }
    if (total_max <= 0) return 0.0;
    return std::clamp(static_cast<f64>(total_hp) / static_cast<f64>(total_max), 0.0, 1.0);
}

void InitBoss(const BossEncounter& program, BossState& ctx) {
    PsxPrimEmitter* const saved_emitter = ctx.prim_emitter;
    ctx = BossState{};
    ctx.boss_id = program.boss_id;
    ctx.prim_emitter = saved_emitter;
    ctx.part_count = std::clamp<u8>(program.part_count, 1u, static_cast<u8>(kMaxBossParts));
    for (usize i = 0u; i < ctx.part_count; ++i) {
        ctx.parts[i] = BossPartState{
            .hp = kDefaultPartMaxHp,
            .max_hp = kDefaultPartMaxHp,
            .scene_record = program.parts[i].scene_record,
            .script_id = program.parts[i].script_id,
            .alive = true,
            .mirror = false,
        };
    }
}

void OnBossEvent(const BossEncounter& program, BossState& ctx, BossEvent evt, u8 active_battler, u16 ability_id) {
    ctx.active_battler = active_battler;
    (void)ability_id;
    if (evt == BossEvent::BattleReset) InitBoss(program, ctx);
}

void TickBoss(const BossEncounter& program, BossState& ctx) {
    ++ctx.tick;

    const usize count = std::min<usize>(ctx.part_count, kMaxBossParts);
    for (usize i = 0u; i < count; ++i) {
        if (program.parts[i].targetable && ctx.parts[i].hp <= 0) {
            ctx.parts[i].hp = 0;
            ctx.parts[i].alive = false;
        }
    }

    const f64 hp_ratio = BossHpRatio(program, ctx);
    const BossPhaseHint hint = BossRules::EvaluatePhaseHint(program.boss_id, hp_ratio);
    ctx.phase_tier = hint.phase_tier;
    ctx.allow_signature = hint.allow_signature;
    ctx.escalate_aoe = hint.escalate_aoe;

    if (program.has_retreat_hp && !ctx.retreat_triggered && hp_ratio <= kRetreatHpThreshold) {
        ctx.retreat_triggered = true;
    }

    if (ctx.prim_emitter != nullptr) {
        for (usize i = 0u; i < count; ++i) {
            if (!ctx.parts[i].alive && program.parts[i].targetable) continue;
            detail::EmitPartQuad(program, ctx, i, *ctx.prim_emitter);
        }
        if (program.emits_overlay_prims) detail::EmitOverlayAccent(*ctx.prim_emitter);
    }
}

BossEndingDecision DecideBossEnding(const BossEncounter& program, BossState& ctx, u8 result_flags, u8 script_var0) {
    ctx.battle_result = result_flags;
    BossEndingDecision decision = BossRules::EvaluateEnding(program.boss_id, result_flags, script_var0);
    if (decision.exit == BossEndingExit::None) {
        decision.exit =
            (result_flags & BossRules::kBattleResultVictory) != 0u ? BossEndingExit::Victory : BossEndingExit::Defeat;
    }
    return decision;
}

void OnGaryMoguEvent(const BossEncounter& program, BossState& ctx, BossEvent evt, u8 active_battler, u16 ability_id) {
    OnBossEvent(program, ctx, evt, active_battler, ability_id);
    if (evt == BossEvent::ActionStart && active_battler == 0u && ability_id == kGaryMogu.whelp_breath_ability) {
        for (usize i = 0u; i < ctx.part_count; ++i) {
            ctx.parts[i].hp = 1;
            ctx.parts[i].max_hp = 1;
        }
        ctx.SetFlag(BossFlag::GaryMoguCharred);
        if (ctx.prim_emitter != nullptr) {
            ctx.prim_emitter->CellSetPalette(kGaryMogu.gary_cell, kGaryMogu.charred_palette, kGaryMogu.charred_palette);
            ctx.prim_emitter->CellSetPalette(kGaryMogu.floor_cell, kGaryMogu.charred_palette,
                                             kGaryMogu.charred_palette);
        }
    }
}

void TickNueRetreat(const BossEncounter& program, BossState& ctx) {
    if (ctx.part_count >= 2u) ctx.parts[1].alive = ctx.parts[0].hp > 0;
    TickBoss(program, ctx);
}

void OnAmalgamEvent(const BossEncounter& program, BossState& ctx, BossEvent evt, u8 active_battler, u16 ability_id) {
    OnBossEvent(program, ctx, evt, active_battler, ability_id);
    if (evt == BossEvent::TurnEnd) ctx.ToggleFlag(BossFlag::AmalgamBarrier);
}

void TickAmalgam(const BossEncounter& program, BossState& ctx) {
    if (ctx.part_count >= 2u) ctx.parts[1].alive = ctx.HasFlag(BossFlag::AmalgamBarrier) && ctx.parts[0].hp > 0;
    TickBoss(program, ctx);
}

void TickBalioSunder(const BossEncounter& program, BossState& ctx) {
    if (ctx.HasFlag(BossFlag::BalioCaptureClamp)) {
        for (usize i = 0u; i < ctx.part_count; ++i) ctx.parts[i].hp = std::max(ctx.parts[i].hp, 1);
    }
    TickBoss(program, ctx);
}

BossEndingDecision DecideBalioSunderEnding(const BossEncounter& program, BossState& ctx, u8 result_flags,
                                           u8 script_var0) {
    BossEndingDecision decision = DecideBossEnding(program, ctx, result_flags, script_var0);
    if ((result_flags & BossRules::kBattleResultVictory) == 0u || ctx.HasFlag(BossFlag::BalioCaptureClamp)) {
        decision.exit = BossEndingExit::ToArea;
        decision.set_sub_step = true;
        decision.sub_step = 1u;
    }
    return decision;
}

void TickStallion(const BossEncounter& program, BossState& ctx) {
    TickBoss(program, ctx);
    constexpr f64 kRegenHpRatio = 0.45;
    constexpr i32 kRegenPct = 15;
    constexpr i32 kPctDiv = 100;
    const f64 ratio = BossHpRatio(program, ctx);
    if (!ctx.HasFlag(BossFlag::StallionRegenUsed) && ratio > 0.0 && ratio <= kRegenHpRatio) {
        ctx.SetFlag(BossFlag::StallionRegenUsed);
        const usize count = std::min<usize>(ctx.part_count, kMaxBossParts);
        for (usize i = 0u; i < count; ++i) {
            if (ctx.parts[i].hp > 0) {
                const i32 heal = std::max<i32>(1, (ctx.parts[i].max_hp * kRegenPct) / kPctDiv);
                ctx.parts[i].hp = std::min(ctx.parts[i].max_hp, ctx.parts[i].hp + heal);
            }
        }
    }
}

BossEndingDecision DecideGarrContestEnding(const BossEncounter& program, BossState& ctx, u8 result_flags,
                                           u8 script_var0) {
    BossEndingDecision decision = DecideBossEnding(program, ctx, result_flags, script_var0);
    decision.exit = BossEndingExit::ToArea;
    decision.set_sub_step = true;
    decision.sub_step = static_cast<u8>((result_flags & BossRules::kBattleResultVictory) != 0u ? 1u : 2u);
    return decision;
}

void OnMikbaWeretigerEvent(const BossEncounter& program, BossState& ctx, BossEvent evt, u8 active_battler,
                           u16 ability_id) {
    OnBossEvent(program, ctx, evt, active_battler, ability_id);
    if (evt == BossEvent::RestartEnd) {
        if (!ctx.reload_party && !ctx.HasFlag(BossFlag::MikbaFirstTurnInserted) && !ctx.rei_low_hp) {
            ctx.SetFlag(BossFlag::MikbaFirstTurnInserted);
            ctx.inserted_first_turn = true;
            ctx.inserted_turn_slot = ctx.rei_party_slot;
        }
    } else if (evt == BossEvent::ActionStart) {
        if (!ctx.HasFlag(BossFlag::MikbaWeretigerGranted) && ctx.HasFlag(BossFlag::MikbaFirstTurnInserted) &&
            active_battler == ctx.rei_party_slot) {
            ctx.forced_ability = true;
            ctx.forced_ability_id = kMikbaWeretiger.weretiger_ability;
            ctx.SetFlag(BossFlag::MikbaWeretigerGranted);
            ctx.weretiger_granted = true;
        }
    }
}

void TickMikbaWeretiger(const BossEncounter& program, BossState& ctx) {
    TickBoss(program, ctx);
    if (!ctx.parts[0].alive) {
        ctx.SetFlag(BossFlag::MikbaDefeatSpinActive);
        if (ctx.defeat_sub_step < kDefeatStepHumanForm) {
            ctx.spin_angle = static_cast<u16>(ctx.spin_angle + ctx.spin_timer);
            if (ctx.spin_width > kMikbaWeretiger.spin_min_size) --ctx.spin_width;
            if (ctx.spin_height > kMikbaWeretiger.spin_min_size) --ctx.spin_height;
            if ((ctx.tick & kSpinTimerIncrementMask) != 0u) ++ctx.spin_timer;
            if (ctx.prim_emitter != nullptr) detail::EmitSpinningSprite(ctx, *ctx.prim_emitter);
            if (ctx.spin_timer >= kMikbaWeretiger.spin_end_timer) {
                ctx.defeat_sub_step = kDefeatStepHumanForm;
                ctx.parts[0].scene_record = kMikbaWeretiger.human_form_scene_record;
                ctx.parts[0].mirror = true;
                ctx.parts[0].script_id = kMikbaHumanScriptId;
            }
        }
    }
}

BossEndingDecision DecideMikbaWeretigerEnding(const BossEncounter& program, BossState& ctx, u8 result_flags,
                                              u8 script_var0) {
    if ((result_flags & BossRules::kBattleResultVictory) != 0u && !ctx.HasFlag(BossFlag::MikbaWeretigerGranted)) {
        ctx.SetFlag(BossFlag::MikbaWeretigerGranted);
        ctx.weretiger_granted = true;
    }
    return DecideBossEnding(program, ctx, result_flags, script_var0);
}

void TickMyriaFinal(const BossEncounter& program, BossState& ctx) {
    TickBoss(program, ctx);
    constexpr f64 kDesperationHpRatio = 0.15;
    constexpr f64 kHolocaustHpRatio = 0.45;
    constexpr f64 kStatusWaveHpRatio = 0.75;
    constexpr u8 kPhaseTierDesperation = 4u;
    const f64 ratio = BossHpRatio(program, ctx);
    if (ratio > 0.0 && ratio <= kDesperationHpRatio) {
        ctx.phase_tier = kPhaseTierDesperation;
        ctx.SetFlag(BossFlag::MyriaDesperation | BossFlag::MyriaHolocaust | BossFlag::MyriaStatusWave |
                    BossFlag::MyriaSanctuary);
        ctx.allow_signature = true;
        ctx.escalate_aoe = true;
    } else if (ratio <= kHolocaustHpRatio) {
        ctx.SetFlag(BossFlag::MyriaHolocaust | BossFlag::MyriaStatusWave | BossFlag::MyriaSanctuary);
        ctx.allow_signature = true;
        ctx.escalate_aoe = true;
    } else if (ratio <= kStatusWaveHpRatio) {
        ctx.SetFlag(BossFlag::MyriaStatusWave | BossFlag::MyriaSanctuary);
        ctx.allow_signature = true;
    } else {
        ctx.SetFlag(BossFlag::MyriaSanctuary);
    }
    if (ctx.part_count > kPartSlotOverlay) {
        const bool core_alive = ctx.parts[kPartSlotCore].hp > 0;
        ctx.parts[0].alive = core_alive;
        ctx.parts[1].alive = core_alive;
        ctx.parts[kPartSlotOverlay].alive = core_alive && ctx.phase_tier >= 2u;
    }
}

// --- Prologue Gary & Mogu (BOSS001) Compatibility Controller (render/scene/battle.cpp & transitions.cpp) ---
void GaryMoguBoss::Reset(GaryMoguEncounterState& state) noexcept {
    state = GaryMoguEncounterState{};
    state.gary.active_scripts = kGaryMogu.gary_scripts;
    state.mogu.active_scripts = kGaryMogu.mogu_scripts;
}

void GaryMoguBoss::OnBattleEvent(GaryMoguEncounterState& state, BossEvent evt, u8 active_battler, u16 ability_id,
                                 bool reprisal_pending, u8 target_selector) noexcept {
    switch (evt) {
    case BossEvent::ActionStart:
        if (active_battler == 0u && ability_id == kGaryMogu.whelp_breath_ability) {
            state.gary_hp = 1;
            state.gary_max_hp = 1;
            state.mogu_hp = 1;
            state.mogu_max_hp = 1;
            state.ryu_dragon_form = false;
        }
        break;
    case BossEvent::RestartBegin:
        if (reprisal_pending && target_selector == 0u) state.boss_flags |= 1u;
        break;
    case BossEvent::RestartEnd:
        if ((state.boss_flags & 1u) != 0u) state.force_whelp_breath = true;
        break;
    case BossEvent::BattleReset:
        state.ryu_dragon_form = true;
        break;
    case BossEvent::TurnEnd:
    case BossEvent::Tick:
    case BossEvent::EffectsLoaded:
        break;
    }
}

void GaryMoguBoss::StepGaryCollapse(GaryMoguEncounterState& state, i32 sampled_height,
                                    spells::PsxPrimEmitter* emitter) {
    if (state.gary.collapse_step == 0u) {
        if (emitter != nullptr) emitter->EmitAreaCellSetPalette(kGaryMogu.gary_cell, kGaryMogu.charred_palette);
        state.gary.collapse_step = 1u;
    } else if (state.gary.collapse_step == 1u && state.work_timer == 0u) {
        ApplyCharredActorState(state.gary, sampled_height, kGaryMogu.gary_charred_scripts, 1u);
        state.battle_result |= kGaryMogu.battle_result_charred_bit;
        if (emitter != nullptr) emitter->EmitAreaCellSetPalette(kGaryMogu.floor_cell, kGaryMogu.charred_palette);
    }
}

void GaryMoguBoss::StepMoguCollapse(GaryMoguEncounterState& state, i32 sampled_height) noexcept {
    if (state.mogu.collapse_step == 0u) {
        state.work_timer = kGaryMogu.mogu_char_timer;
        state.mogu.collapse_step = 1u;
    } else if (state.mogu.collapse_step == 1u) {
        if (state.work_timer > 0u) --state.work_timer;
        if (state.work_timer == 0u) {
            ApplyCharredActorState(state.mogu, sampled_height, kGaryMogu.mogu_charred_scripts, 0u);
        }
    }
}

GaryMoguEndingResult GaryMoguBoss::ChooseBattleEnding(const GaryMoguEncounterState& state, u8 current_step,
                                                      u8 current_sub_step, bool defeat) noexcept {
    (void)state;
    if (defeat) {
        return {kGaryMogu.defeat_scenario_step, kGaryMogu.defeat_scenario_sub_step, true};
    }
    return {current_step, static_cast<u8>(current_sub_step + 1u), true};
}

void GaryMoguBoss::EndBattleRestoreCharredActors(GaryMoguEncounterState& state) noexcept {
    for (auto [actor, script_id] :
         std::array<std::pair<GaryMoguActorState*, u8>, 2u>{{{&state.gary, 1u}, {&state.mogu, 0u}}}) {
        actor->visible_in_area = true;
        actor->scene_record = kGaryMogu.charred_scene_record;
        actor->mirror = false;
        actor->script_id = script_id;
        actor->charred = true;
    }
}

} // namespace bof3::story::boss
