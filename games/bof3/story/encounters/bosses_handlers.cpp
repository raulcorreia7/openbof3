// [bof3:boss.shared] Clean-room shared boss encounter event and tick handlers (BOSS001..BOSS055).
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
constexpr u32 kBoss034FlagDefeatSpinActive = 1u << 2u;
constexpr u32 kBoss001FlagCharred = 1u << 0u;
constexpr u32 kBossTexIdShift = 4u;
constexpr u8 kBoss034HumanScriptId = 8u;
constexpr u8 kPhaseTierThree = 3u;
constexpr u8 kPartSlotCore = 2u;
constexpr u8 kPartSlotOverlay = 3u;

void EmitPartQuad(const BossOverlayProgram& program, const BossOverlayContext& ctx, usize part_idx,
                  PsxPrimEmitter& emitter) {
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

void EmitSpinningSprite(const BossOverlayContext& ctx, PsxPrimEmitter& emitter) {
    // Rotating and shrinking POLY_FT4 sprite for the BOSS034 defeat transition.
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
    emitter.EmitPolyFt4(quad, kBossTexBase + static_cast<u64>(kBoss034HumanFormSceneRecord), kBossOtOverlay,
                        kBossLayerUi, true, PsxAbrMode::HalfAlpha, true);
}

} // namespace

f64 BossComputeHpRatio(const BossOverlayProgram& program, const BossOverlayContext& ctx) noexcept {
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

void BossSharedInit(const BossOverlayProgram& program, BossOverlayContext& ctx) {
    PsxPrimEmitter* const saved_emitter = ctx.prim_emitter;
    ctx = BossOverlayContext{};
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

void BossSharedOnEvent(const BossOverlayProgram& program, BossOverlayContext& ctx, BossOverlayEvent evt,
                       u8 active_battler, u16 ability_id) {
    ctx.active_battler = active_battler;
    (void)ability_id;
    if (evt == BossOverlayEvent::BattleReset) {
        BossSharedInit(program, ctx);
    }
}

void BossSharedOnTick(const BossOverlayProgram& program, BossOverlayContext& ctx) {
    ++ctx.tick;

    // Update part liveness and phase tier via shared BossRules.
    const usize count = std::min<usize>(ctx.part_count, kMaxBossParts);
    for (usize i = 0u; i < count; ++i) {
        if (program.parts[i].targetable && ctx.parts[i].hp <= 0) {
            ctx.parts[i].hp = 0;
            ctx.parts[i].alive = false;
        }
    }

    const f64 hp_ratio = BossComputeHpRatio(program, ctx);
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

BossEndingDecision BossSharedOnEnding(const BossOverlayProgram& program, BossOverlayContext& ctx, u8 result_flags,
                                      u8 script_var0) {
    ctx.battle_result = result_flags;
    BossEndingDecision decision = BossRules::EvaluateEnding(program.boss_id, result_flags, script_var0);
    if (decision.exit == BossEndingExit::None) {
        decision.exit =
            (result_flags & BossRules::kBattleResultVictory) != 0u ? BossEndingExit::Victory : BossEndingExit::Defeat;
    }
    return decision;
}

void Boss001OnEvent(const BossOverlayProgram& program, BossOverlayContext& ctx, BossOverlayEvent evt, u8 active_battler,
                    u16 ability_id) {
    BossSharedOnEvent(program, ctx, evt, active_battler, ability_id);
    if (evt == BossOverlayEvent::ActionStart && active_battler == 0u && ability_id == kBoss001WhelpBreathId) {
        for (usize i = 0u; i < ctx.part_count; ++i) {
            ctx.parts[i].hp = 1;
            ctx.parts[i].max_hp = 1;
        }
        ctx.boss_flags |= kBoss001FlagCharred;
        if (ctx.prim_emitter != nullptr) {
            ctx.prim_emitter->CellSetPalette(kBoss001CellGary, kBoss001CharPalette, kBoss001CharPalette);
            ctx.prim_emitter->CellSetPalette(kBoss001CellFloor, kBoss001CharPalette, kBoss001CharPalette);
        }
    }
}

void Boss002OnTick(const BossOverlayProgram& program, BossOverlayContext& ctx) {
    if (ctx.part_count >= 2u) {
        ctx.parts[1].alive = ctx.parts[0].hp > 0;
    }
    BossSharedOnTick(program, ctx);
}

void Boss012OnEvent(const BossOverlayProgram& program, BossOverlayContext& ctx, BossOverlayEvent evt, u8 active_battler,
                    u16 ability_id) {
    BossSharedOnEvent(program, ctx, evt, active_battler, ability_id);
    if (evt == BossOverlayEvent::TurnEnd) {
        ctx.boss_flags ^= kBoss012FlagBarrierActive;
    }
}

void Boss012OnTick(const BossOverlayProgram& program, BossOverlayContext& ctx) {
    if (ctx.part_count >= 2u) {
        ctx.parts[1].alive = (ctx.boss_flags & kBoss012FlagBarrierActive) != 0u && ctx.parts[0].hp > 0;
    }
    BossSharedOnTick(program, ctx);
}

void Boss013OnTick(const BossOverlayProgram& program, BossOverlayContext& ctx) {
    // Retail boss013: Balio & Sunder capture battle clamps both to HP >= 1 when capture flag is set.
    if ((ctx.boss_flags & kBoss013FlagCaptureClamp) != 0u) {
        for (usize i = 0u; i < ctx.part_count; ++i) {
            ctx.parts[i].hp = std::max(ctx.parts[i].hp, 1);
        }
    }
    BossSharedOnTick(program, ctx);
}

BossEndingDecision Boss013OnEnding(const BossOverlayProgram& program, BossOverlayContext& ctx, u8 result_flags,
                                   u8 script_var0) {
    BossEndingDecision decision = BossSharedOnEnding(program, ctx, result_flags, script_var0);
    const bool victory = (result_flags & BossRules::kBattleResultVictory) != 0u;
    if (!victory || (ctx.boss_flags & kBoss013FlagCaptureClamp) != 0u) {
        decision.exit = BossEndingExit::ToArea;
        decision.set_sub_step = true;
        decision.sub_step = 1u;
    }
    return decision;
}

void Boss024OnTick(const BossOverlayProgram& program, BossOverlayContext& ctx) {
    BossSharedOnTick(program, ctx);
    constexpr f64 kBoss024RegenHpRatio = 0.45;
    constexpr i32 kBoss024RegenPct = 15;
    constexpr i32 kBoss024PctDiv = 100;
    const f64 ratio = BossComputeHpRatio(program, ctx);
    if ((ctx.boss_flags & kBoss024FlagRegenUsed) == 0u && ratio > 0.0 && ratio <= kBoss024RegenHpRatio) {
        ctx.boss_flags |= kBoss024FlagRegenUsed;
        const usize count = std::min<usize>(ctx.part_count, kMaxBossParts);
        for (usize i = 0u; i < count; ++i) {
            if (ctx.parts[i].hp > 0) {
                const i32 heal = std::max<i32>(1, (ctx.parts[i].max_hp * kBoss024RegenPct) / kBoss024PctDiv);
                ctx.parts[i].hp = std::min(ctx.parts[i].max_hp, ctx.parts[i].hp + heal);
            }
        }
    }
}

BossEndingDecision Boss031OnEnding(const BossOverlayProgram& program, BossOverlayContext& ctx, u8 result_flags,
                                   u8 script_var0) {
    BossEndingDecision decision = BossSharedOnEnding(program, ctx, result_flags, script_var0);
    decision.exit = BossEndingExit::ToArea;
    decision.set_sub_step = true;
    decision.sub_step = static_cast<u8>((result_flags & BossRules::kBattleResultVictory) != 0u ? 1u : 2u);
    return decision;
}

void Boss034OnEvent(const BossOverlayProgram& program, BossOverlayContext& ctx, BossOverlayEvent evt, u8 active_battler,
                    u16 ability_id) {
    BossSharedOnEvent(program, ctx, evt, active_battler, ability_id);

    // Mikba encounter scripted event handling (BOSS034).
    if (evt == BossOverlayEvent::RestartEnd) {
        if (!ctx.reload_party && (ctx.boss_flags & kBoss034FlagFirstTurnInserted) == 0u && !ctx.rei_low_hp) {
            ctx.boss_flags |= kBoss034FlagFirstTurnInserted;
            ctx.inserted_first_turn = true;
            ctx.inserted_turn_slot = ctx.rei_party_slot;
        }
    } else if (evt == BossOverlayEvent::ActionStart) {
        if ((ctx.boss_flags & kBoss034FlagWeretigerGranted) == 0u &&
            (ctx.boss_flags & kBoss034FlagFirstTurnInserted) != 0u && active_battler == ctx.rei_party_slot) {
            ctx.forced_ability = true;
            ctx.forced_ability_id = kAbilityWeretiger;
            ctx.boss_flags |= kBoss034FlagWeretigerGranted;
            ctx.weretiger_granted = true;
        }
    }
}

void Boss034OnTick(const BossOverlayProgram& program, BossOverlayContext& ctx) {
    BossSharedOnTick(program, ctx);

    // Retail boss034 spinning defeat sequence (Boss_StepSpinEffect -> Boss_StartHumanForm).
    if (!ctx.parts[0].alive) {
        ctx.boss_flags |= kBoss034FlagDefeatSpinActive;
        if (ctx.defeat_sub_step < kDefeatStepHumanForm) {
            ctx.spin_angle = static_cast<u16>(ctx.spin_angle + ctx.spin_timer);
            if (ctx.spin_width > kBoss034SpinMinSize) {
                --ctx.spin_width;
            }
            if (ctx.spin_height > kBoss034SpinMinSize) {
                --ctx.spin_height;
            }
            if ((ctx.tick & kSpinTimerIncrementMask) != 0u) {
                ++ctx.spin_timer;
            }
            if (ctx.prim_emitter != nullptr) {
                EmitSpinningSprite(ctx, *ctx.prim_emitter);
            }
            if (ctx.spin_timer >= kBoss034SpinEndTimer) {
                ctx.defeat_sub_step = kDefeatStepHumanForm;
                ctx.parts[0].scene_record = kBoss034HumanFormSceneRecord;
                ctx.parts[0].mirror = true;
                ctx.parts[0].script_id = kBoss034HumanScriptId;
            }
        }
    }
}

BossEndingDecision Boss034OnEnding(const BossOverlayProgram& program, BossOverlayContext& ctx, u8 result_flags,
                                   u8 script_var0) {
    if ((result_flags & BossRules::kBattleResultVictory) != 0u &&
        (ctx.boss_flags & kBoss034FlagWeretigerGranted) == 0u) {
        ctx.boss_flags |= kBoss034FlagWeretigerGranted;
        ctx.weretiger_granted = true;
    }
    return BossSharedOnEnding(program, ctx, result_flags, script_var0);
}

void Boss055OnTick(const BossOverlayProgram& program, BossOverlayContext& ctx) {
    // Retail boss055 (Myria): 4-layer body (Lower, Upper, Core, Cast/Holocaust Overlay) and 4 HP phase tiers.
    BossSharedOnTick(program, ctx);
    constexpr f64 kDesperationHpRatio = 0.15;
    constexpr f64 kHolocaustHpRatio = 0.45;
    constexpr f64 kStatusWaveHpRatio = 0.75;
    constexpr u8 kPhaseTierDesperation = 4u;
    const f64 ratio = BossComputeHpRatio(program, ctx);
    if (ratio > 0.0 && ratio <= kDesperationHpRatio) {
        ctx.phase_tier = kPhaseTierDesperation;
        ctx.boss_flags |=
            kBoss055FlagDesperation | kBoss055FlagHolocaust | kBoss055FlagStatusWave | kBoss055FlagSanctuary;
        ctx.allow_signature = true;
        ctx.escalate_aoe = true;
    } else if (ratio <= kHolocaustHpRatio) {
        ctx.boss_flags |= kBoss055FlagHolocaust | kBoss055FlagStatusWave | kBoss055FlagSanctuary;
        ctx.allow_signature = true;
        ctx.escalate_aoe = true;
    } else if (ratio <= kStatusWaveHpRatio) {
        ctx.boss_flags |= kBoss055FlagStatusWave | kBoss055FlagSanctuary;
        ctx.allow_signature = true;
    } else {
        ctx.boss_flags |= kBoss055FlagSanctuary;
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
    state.gary.active_scripts = kBossGaryScripts;
    state.mogu.active_scripts = kBossMoguScripts;
}

void GaryMoguBoss::OnBattleEvent(GaryMoguEncounterState& state, BossEventMode mode, u8 active_battler, u16 ability_id,
                                 bool reprisal_pending, u8 target_selector) noexcept {
    switch (mode) {
    case BossEventMode::ActionStart:
        if (active_battler == 0u && ability_id == kBoss001AbilityWhelpBreath) {
            state.gary_hp = 1;
            state.gary_max_hp = 1;
            state.mogu_hp = 1;
            state.mogu_max_hp = 1;
            state.ryu_dragon_form = false;
        }
        break;
    case BossEventMode::RestartBegin:
        if (reprisal_pending && target_selector == 0u) {
            state.boss_flags |= 1u;
        }
        break;
    case BossEventMode::RestartEnd:
        if ((state.boss_flags & 1u) != 0u) {
            state.force_whelp_breath = true;
        }
        break;
    case BossEventMode::BattleReset:
        state.ryu_dragon_form = true;
        break;
    case BossEventMode::TurnEnd:
    case BossEventMode::Tick:
    case BossEventMode::EffectsLoaded:
        break;
    }
}

void GaryMoguBoss::StepGaryCollapse(GaryMoguEncounterState& state, i32 sampled_height,
                                    spells::PsxPrimEmitter* emitter) {
    if (state.gary.collapse_step == 0u) {
        if (emitter != nullptr) {
            emitter->EmitAreaCellSetPalette(kBoss001CharCellGary, kBoss001CharPalette);
        }
        state.gary.collapse_step = 1u;
        return;
    }
    if (state.gary.collapse_step == 1u) {
        if (state.work_timer == 0u) {
            state.gary.pos_y_fixed += kBoss001CoordHalf;
            state.gary.pos_z_int = sampled_height;
            state.gary.scene_record = kBoss001CharSceneRecord;
            state.gary.active_scripts = kBossGaryCharredScripts;
            state.gary.mirror = false;
            state.gary.script_id = 1u;
            state.gary.charred = true;
            state.battle_result |= kBoss001BattleResultCharredBit;
            if (emitter != nullptr) {
                emitter->EmitAreaCellSetPalette(kBoss001CharCellFloor, kBoss001CharPalette);
            }
            state.gary.collapse_step = 2u;
        }
    }
}

void GaryMoguBoss::StepMoguCollapse(GaryMoguEncounterState& state, i32 sampled_height) noexcept {
    if (state.mogu.collapse_step == 0u) {
        state.work_timer = kBoss001MoguCharTimer;
        state.mogu.collapse_step = 1u;
        return;
    }
    if (state.mogu.collapse_step == 1u) {
        if (state.work_timer > 0u) --state.work_timer;
        if (state.work_timer == 0u) {
            state.mogu.pos_y_fixed += kBoss001CoordHalf;
            state.mogu.pos_z_int = sampled_height;
            state.mogu.scene_record = kBoss001CharSceneRecord;
            state.mogu.active_scripts = kBossMoguCharredScripts;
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
            .scenario_step = kBoss001DefeatScenarioStep,
            .scenario_sub_step = kBoss001DefeatScenarioSubStep,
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
    state.gary.scene_record = kBoss001CharSceneRecord;
    state.gary.mirror = false;
    state.gary.script_id = 1u;
    state.gary.charred = true;

    state.mogu.visible_in_area = true;
    state.mogu.scene_record = kBoss001CharSceneRecord;
    state.mogu.mirror = false;
    state.mogu.script_id = 0u;
    state.mogu.charred = true;
}

} // namespace bof3::story::boss
