// [bof3:boss.shared] Shared boss encounter event and tick handlers (BOSS001..BOSS055).
// Source: bof3-decomp src/overlays/boss/boss001/13/ .. boss055/16/, src/overlays/boss/shared/
#include <bof3/story/encounters/bosses.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>

namespace bof3::story::boss {
namespace {

constexpr f32 kPi = std::numbers::pi_v<f32>;
constexpr f32 kTwoPi = 2.0f * kPi;
constexpr f64 kRetreatHpThreshold = 0.25;
constexpr i32 kDefaultPartMaxHp = 1000;
constexpr u32 kBossLayerUi = 1u;
constexpr u32 kBossLayerScene = 2u;
constexpr i32 kBossOtOverlay = 20;
constexpr i32 kBossOtPart = 40;
constexpr u64 kBossTexBase = 0xB500u;
constexpr u8 kFullAlpha = 0xFFu;
constexpr u8 kNeutralRgb = 0x80u;
constexpr u8 kPhase2Red = 224u;
constexpr u8 kPhase3Red = 255u;
constexpr u8 kPhase3Blue = 96u;
constexpr f32 kPartSpacingX = 0.75f;
constexpr f32 kPartHalfExtent = 0.35f;
constexpr f32 kSpinAngleScale = 16.0f / 4096.0f;
constexpr f32 kSpinPixelScale = 1.0f / 100.0f;
constexpr u8 kSpinTimerIncrementMask = 7u;
constexpr u8 kDefeatStepHumanForm = 4u;
constexpr u32 kBossTexIdShift = 4u;
constexpr u8 kMikbaHumanScriptId = 8u;
constexpr u8 kPhaseTierThree = 3u;
constexpr u8 kPartSlotCore = 2u;
constexpr u8 kPartSlotOverlay = 3u;

void EmitPartQuad(const BossEncounter& program, const BossState& ctx, usize part_idx, PsxPrimEmitter& emitter) {
    const f32 cx = (static_cast<f32>(part_idx) - 0.5f * static_cast<f32>(ctx.part_count - 1u)) * kPartSpacingX;
    const f32 cy = program.parts[part_idx].overlay_layer ? kPartHalfExtent : 0.0f;
    u8 r = kNeutralRgb;
    if (ctx.phase_tier >= kPhaseTierThree) {
        r = kPhase3Red;
    } else if (ctx.phase_tier == 2u) {
        r = kPhase2Red;
    }
    const u8 g = kNeutralRgb;
    const u8 b = ctx.phase_tier >= kPhaseTierThree ? kPhase3Blue : kNeutralRgb;
    const PsxAbrMode abr = program.parts[part_idx].overlay_layer ? PsxAbrMode::Additive : PsxAbrMode::HalfAlpha;
    const std::array<PsxVertex, kPsxQuadVertexCount> quad{{
        {.position = {cx - kPartHalfExtent, cy - kPartHalfExtent, 0.0f},
         .uv = {0.0f, 0.0f},
         .r = r,
         .g = g,
         .b = b,
         .a = kFullAlpha},
        {.position = {cx + kPartHalfExtent, cy - kPartHalfExtent, 0.0f},
         .uv = {1.0f, 0.0f},
         .r = r,
         .g = g,
         .b = b,
         .a = kFullAlpha},
        {.position = {cx - kPartHalfExtent, cy + kPartHalfExtent, 0.0f},
         .uv = {0.0f, 1.0f},
         .r = r,
         .g = g,
         .b = b,
         .a = kFullAlpha},
        {.position = {cx + kPartHalfExtent, cy + kPartHalfExtent, 0.0f},
         .uv = {1.0f, 1.0f},
         .r = r,
         .g = g,
         .b = b,
         .a = kFullAlpha},
    }};
    emitter.EmitPolyFt4(quad, kBossTexBase + (static_cast<u64>(program.boss_id) << kBossTexIdShift) + part_idx,
                        program.parts[part_idx].overlay_layer ? kBossOtOverlay : kBossOtPart,
                        program.parts[part_idx].overlay_layer ? kBossLayerUi : kBossLayerScene,
                        program.parts[part_idx].overlay_layer, abr, program.parts[part_idx].overlay_layer);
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
        {.position = rot(-hw, -hh),
         .uv = {0.0f, 0.0f},
         .r = kNeutralRgb,
         .g = kNeutralRgb,
         .b = kNeutralRgb,
         .a = kFullAlpha},
        {.position = rot(hw, -hh),
         .uv = {1.0f, 0.0f},
         .r = kNeutralRgb,
         .g = kNeutralRgb,
         .b = kNeutralRgb,
         .a = kFullAlpha},
        {.position = rot(-hw, hh),
         .uv = {0.0f, 1.0f},
         .r = kNeutralRgb,
         .g = kNeutralRgb,
         .b = kNeutralRgb,
         .a = kFullAlpha},
        {.position = rot(hw, hh),
         .uv = {1.0f, 1.0f},
         .r = kNeutralRgb,
         .g = kNeutralRgb,
         .b = kNeutralRgb,
         .a = kFullAlpha},
    }};
    emitter.EmitPolyFt4(quad, kBossTexBase + static_cast<u64>(kMikbaWeretiger.human_form_scene_record), kBossOtOverlay,
                        kBossLayerUi, true, PsxAbrMode::HalfAlpha, true);
}

} // namespace

f64 BossHpRatio(const BossEncounter& program, const BossState& ctx) noexcept {
    i64 total_hp = 0;
    i64 total_max = 0;
    const usize count = std::min<usize>(ctx.part_count, kMaxBossParts);
    for (usize i = 0u; i < count; ++i) {
        if (!program.parts[i].targetable) {
            continue;
        }
        total_hp += std::max<i32>(0, ctx.parts[i].hp);
        total_max += std::max<i32>(1, ctx.parts[i].max_hp);
    }
    if (total_max <= 0) {
        return 0.0;
    }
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
    if (evt == BossEvent::BattleReset) {
        InitBoss(program, ctx);
    }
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
            if (!ctx.parts[i].alive && program.parts[i].targetable) {
                continue;
            }
            EmitPartQuad(program, ctx, i, *ctx.prim_emitter);
        }
        if (program.emits_overlay_prims) {
            const std::array<PsxVertex, kPsxTriVertexCount> accent{{
                {.position = {0.0f, kPartHalfExtent, 0.0f},
                 .r = kPhase2Red,
                 .g = kNeutralRgb,
                 .b = kPhase3Blue,
                 .a = kFullAlpha},
                {.position = {-kPartHalfExtent, 0.0f, 0.0f},
                 .r = kNeutralRgb,
                 .g = kNeutralRgb,
                 .b = kPhase2Red,
                 .a = kFullAlpha},
                {.position = {kPartHalfExtent, 0.0f, 0.0f},
                 .r = kNeutralRgb,
                 .g = kNeutralRgb,
                 .b = kPhase2Red,
                 .a = kFullAlpha},
            }};
            ctx.prim_emitter->EmitPolyG3(accent, kBossOtOverlay, kBossLayerUi, true, PsxAbrMode::Additive, true);
        }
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
    if (ctx.part_count >= 2u) {
        ctx.parts[1].alive = ctx.parts[0].hp > 0;
    }
    TickBoss(program, ctx);
}

void OnAmalgamEvent(const BossEncounter& program, BossState& ctx, BossEvent evt, u8 active_battler, u16 ability_id) {
    OnBossEvent(program, ctx, evt, active_battler, ability_id);
    if (evt == BossEvent::TurnEnd) {
        ctx.ToggleFlag(BossFlag::AmalgamBarrier);
    }
}

void TickAmalgam(const BossEncounter& program, BossState& ctx) {
    if (ctx.part_count >= 2u) {
        ctx.parts[1].alive = ctx.HasFlag(BossFlag::AmalgamBarrier) && ctx.parts[0].hp > 0;
    }
    TickBoss(program, ctx);
}

void TickBalioSunder(const BossEncounter& program, BossState& ctx) {
    // Capture battle clamps both to HP >= 1 when capture flag is set.
    if (ctx.HasFlag(BossFlag::BalioCaptureClamp)) {
        for (usize i = 0u; i < ctx.part_count; ++i) {
            ctx.parts[i].hp = std::max(ctx.parts[i].hp, 1);
        }
    }
    TickBoss(program, ctx);
}

BossEndingDecision DecideBalioSunderEnding(const BossEncounter& program, BossState& ctx, u8 result_flags,
                                           u8 script_var0) {
    BossEndingDecision decision = DecideBossEnding(program, ctx, result_flags, script_var0);
    const bool victory = (result_flags & BossRules::kBattleResultVictory) != 0u;
    if (!victory || ctx.HasFlag(BossFlag::BalioCaptureClamp)) {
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

    // Spinning defeat sequence -> human form transition.
    if (!ctx.parts[0].alive) {
        ctx.SetFlag(BossFlag::MikbaDefeatSpinActive);
        if (ctx.defeat_sub_step < kDefeatStepHumanForm) {
            ctx.spin_angle = static_cast<u16>(ctx.spin_angle + ctx.spin_timer);
            if (ctx.spin_width > kMikbaWeretiger.spin_min_size) {
                --ctx.spin_width;
            }
            if (ctx.spin_height > kMikbaWeretiger.spin_min_size) {
                --ctx.spin_height;
            }
            if ((ctx.tick & kSpinTimerIncrementMask) != 0u) {
                ++ctx.spin_timer;
            }
            if (ctx.prim_emitter != nullptr) {
                EmitSpinningSprite(ctx, *ctx.prim_emitter);
            }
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
    // 4-layer body (Lower, Upper, Core, Cast/Holocaust Overlay) and 4 HP phase tiers.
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

} // namespace bof3::story::boss

// --- Prologue Gary & Mogu (BOSS001) Controller ---
namespace bof3::story::boss {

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
        if (reprisal_pending && target_selector == 0u) {
            state.boss_flags |= 1u;
        }
        break;
    case BossEvent::RestartEnd:
        if ((state.boss_flags & 1u) != 0u) {
            state.force_whelp_breath = true;
        }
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
        if (emitter != nullptr) {
            emitter->EmitAreaCellSetPalette(kGaryMogu.gary_cell, kGaryMogu.charred_palette);
        }
        state.gary.collapse_step = 1u;
        return;
    }
    if (state.gary.collapse_step == 1u) {
        if (state.work_timer == 0u) {
            state.gary.pos_y_fixed += kGaryMogu.coord_half;
            state.gary.pos_z_int = sampled_height;
            state.gary.scene_record = kGaryMogu.charred_scene_record;
            state.gary.active_scripts = kGaryMogu.gary_charred_scripts;
            state.gary.mirror = false;
            state.gary.script_id = 1u;
            state.gary.charred = true;
            state.battle_result |= kGaryMogu.battle_result_charred_bit;
            if (emitter != nullptr) {
                emitter->EmitAreaCellSetPalette(kGaryMogu.floor_cell, kGaryMogu.charred_palette);
            }
            state.gary.collapse_step = 2u;
        }
    }
}

void GaryMoguBoss::StepMoguCollapse(GaryMoguEncounterState& state, i32 sampled_height) noexcept {
    if (state.mogu.collapse_step == 0u) {
        state.work_timer = kGaryMogu.mogu_char_timer;
        state.mogu.collapse_step = 1u;
        return;
    }
    if (state.mogu.collapse_step == 1u) {
        if (state.work_timer > 0u) {
            --state.work_timer;
        }
        if (state.work_timer == 0u) {
            state.mogu.pos_y_fixed += kGaryMogu.coord_half;
            state.mogu.pos_z_int = sampled_height;
            state.mogu.scene_record = kGaryMogu.charred_scene_record;
            state.mogu.active_scripts = kGaryMogu.mogu_charred_scripts;
            state.mogu.mirror = false;
            state.mogu.script_id = 0u;
            state.mogu.charred = true;
            state.mogu.collapse_step = 2u;
        }
    }
}

GaryMoguEndingResult GaryMoguBoss::ChooseBattleEnding(const GaryMoguEncounterState& state, u8 current_step,
                                                      u8 current_sub_step, bool defeat) noexcept {
    (void)state;
    if (defeat) {
        return GaryMoguEndingResult{
            .scenario_step = kGaryMogu.defeat_scenario_step,
            .scenario_sub_step = kGaryMogu.defeat_scenario_sub_step,
            .end_to_area = true,
        };
    }
    return GaryMoguEndingResult{
        .scenario_step = current_step,
        .scenario_sub_step = static_cast<u8>(current_sub_step + 1u),
        .end_to_area = true,
    };
}

void GaryMoguBoss::EndBattleRestoreCharredActors(GaryMoguEncounterState& state) noexcept {
    state.gary.visible_in_area = true;
    state.gary.scene_record = kGaryMogu.charred_scene_record;
    state.gary.mirror = false;
    state.gary.script_id = 1u;
    state.gary.charred = true;

    state.mogu.visible_in_area = true;
    state.mogu.scene_record = kGaryMogu.charred_scene_record;
    state.mogu.mirror = false;
    state.mogu.script_id = 0u;
    state.mogu.charred = true;
}

} // namespace bof3::story::boss
