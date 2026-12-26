#include "formulas_internal.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>

namespace sim::scaling {
namespace {
constexpr core::i64 kStatCapDivisor = 4;
constexpr double kConsumableFloor = 0.25;
constexpr core::usize kEnemyTypeOverrideSlots = 256U;
constexpr core::usize kEncounterOverrideSlots = 512U;
constexpr core::usize kFamilyOverrideSlots = 8U;

ScalingConfig s_active_scaling_config = DefaultScalingConfig();
EnemyScalingOverride s_global_enemy_override{};
std::array<EnemyScalingOverride, kEnemyTypeOverrideSlots> s_enemy_type_overrides{};
std::array<EnemyScalingOverride, kEncounterOverrideSlots> s_encounter_overrides{};
std::array<EnemyScalingOverride, kFamilyOverrideSlots> s_family_overrides{};
std::atomic<bool> s_has_enemy_overrides{false};

[[nodiscard]] bool HasLevelChanged(bool skip_level, int base_level, int effective_level) noexcept {
    return !skip_level && base_level > 0 && effective_level > 0 && effective_level != base_level;
}

[[nodiscard]] bool IsBossScaledTarget(bool is_boss, EnemyEncounterTier eff_tier, EnemyEncounterTier raw_tier) noexcept {
    return IsBossEncounterTier(eff_tier) || (is_boss && raw_tier != EnemyEncounterTier::ScriptedEvent);
}

[[nodiscard]] double EnemyCurveStatMult(const ScaleCurveProfile& profile, EnemyStatKind kind) noexcept {
    if (kind == EnemyStatKind::Hp) {
        return profile.enemy_stat_mult * profile.enemy_hp_mult;
    }
    if (kind == EnemyStatKind::Defense) {
        return (1.0 + (kDefenseMultDamp * (profile.enemy_stat_mult - 1.0))) * profile.enemy_def_mult;
    }
    return profile.enemy_stat_mult;
}

[[nodiscard]] bool WantsBossPressure(bool is_boss, bool level_changed, int world_tier, ScaleCurve curve,
                                     EnemyStatKind kind) noexcept {
    return is_boss && (level_changed || world_tier > kWorldTierNeutral || curve != ScaleCurve::Off) &&
           (kind == EnemyStatKind::Hp || kind == EnemyStatKind::Power || kind == EnemyStatKind::Intelligence);
}

[[nodiscard]] double EvalDragonTrialProgression(int tier, int party_avg_level, int max_level,
                                                const ScalingConfig& cfg) noexcept {
    if (tier <= kWorldTierNeutral || party_avg_level <= kMaxLevelClassic || max_level <= kMaxLevelClassic) {
        return 1.0;
    }
    const int max_t = std::max(1, cfg.dragon_tier.max_tier);
    const double t_frac = static_cast<double>(std::min(tier, max_t)) / static_cast<double>(max_t);
    const auto over = static_cast<double>(party_avg_level - kMaxLevelClassic);
    const double knee = std::max(1.0, cfg.dragon_tier.post_game_log_knee);
    return 1.0 + (cfg.dragon_tier.post_game_log_coeff * std::log(1.0 + (over / knee)) * t_frac);
}

[[nodiscard]] double WorldTierEnemyMult(int world_tier, int party_avg_level, int effective_level, int max_level,
                                        bool is_boss, int boss_scaling_mode, EnemyStatKind kind,
                                        const ScalingConfig& cfg, bool for_ability = false) noexcept {
    if (world_tier == kWorldTierNeutral) {
        return 1.0;
    }
    const WorldTierProfile p = EvalWorldTierProfile(
        world_tier, ResolvePartyAvgLevelForWorldTier(party_avg_level, effective_level), max_level, &cfg);
    if (for_ability) {
        return p.ability_mult;
    }
    double base = p.core_mult;
    switch (kind) {
    case EnemyStatKind::Hp:
        base = p.hp_mult;
        break;
    case EnemyStatKind::Ap:
        base = p.ap_mult;
        break;
    case EnemyStatKind::Defense:
        base = p.def_mult;
        break;
    case EnemyStatKind::Agility:
        base = p.agi_mult;
        break;
    case EnemyStatKind::Power:
    case EnemyStatKind::Intelligence:
    default:
        break;
    }
    return base * cfg.BossDtStatMult(world_tier, is_boss, kind, boss_scaling_mode);
}

[[nodiscard]] core::i64 EvalPhysicalDefenderStat(const CombatStatBlock& def) noexcept {
    return def.defense <= 0 ? 0 : (def.defense + (def.agility / kBreathDefAgiOrLvlWeight));
}

[[nodiscard]] core::i64 EvalBreathDefenderStat(const CombatStatBlock& def) noexcept {
    if (def.max_hp <= 0 && def.level <= 0) {
        return 0;
    }
    return (def.max_hp / 2) + (def.level * kBreathDefAgiOrLvlWeight);
}

[[nodiscard]] double EvalAbilityOpposedMult(core::i64 atk_stat, core::i64 def_stat, core::i32 scaling_pct,
                                            ScaleCurve curve, const ScalingConfig& cfg,
                                            core::i64 max_upward_pct = 0) noexcept {
    core::i64 pct = EvalOpposedFactorPct(atk_stat, def_stat, scaling_pct, curve, &cfg);
    if (max_upward_pct > 0) {
        pct = std::min(pct, max_upward_pct);
    }
    return EvalPercentMult(pct);
}

[[nodiscard]] double EvalPartyAbilityStatMult(const AbilityScaleRequest& req, core::i64 atk_stat, core::i64 soft_cap,
                                              double cap_pct, double half_k, core::i32 pct,
                                              const ScalingConfig& cfg) noexcept {
    return EvalPercentMult(EvalBoundedStatBonusPct(atk_stat, soft_cap, cap_pct, half_k, pct, true, req.curve,
                                                   req.extra_edge_pct, req.comeback_pct, &cfg));
}

struct AbilityPlanRatios {
    double stat_mult = 1.0;
    double opposed_mult = 1.0;
};

[[nodiscard]] AbilityPlanRatios EvalPartyPhysRatios(const AbilityScaleRequest& req, const ScaleCurveProfile& profile,
                                                    const ScalingConfig& cfg) noexcept {
    const core::i64 atk = req.category == AbilityScaleCategory::PhysicalAttack
                              ? (req.attacker.power + (req.attacker.agility / kSkillAgiHalfDivisor))
                              : EvalCompositeStat(req.attacker, req.primary_axis, req.secondary_axis);
    return {
        .stat_mult = EvalPartyAbilityStatMult(req, atk, kSkillStatSoftCap, profile.skill_cap_pct, kSkillPwrHalfK,
                                              req.skill_pwr_scaling, cfg),
        .opposed_mult =
            EvalAbilityOpposedMult(atk, EvalPhysicalDefenderStat(req.defender), req.skill_pwr_scaling, req.curve, cfg),
    };
}

[[nodiscard]] AbilityPlanRatios EvalPartyBreathRatios(const AbilityScaleRequest& req, const ScaleCurveProfile& profile,
                                                      const ScalingConfig& cfg) noexcept {
    const core::i32 setting = req.skill_pwr_scaling != 0 ? req.skill_pwr_scaling : req.magic_int_scaling;
    double stat_mult = 1.0;
    if (req.attacker.max_hp > 0 && setting != 0) {
        stat_mult = EvalPartyAbilityStatMult(req, req.attacker.max_hp, kBreathHpSoftCap, profile.breath_cap_pct,
                                             kBreathHpHalfK, setting, cfg);
    }
    return {
        .stat_mult = stat_mult,
        .opposed_mult =
            EvalAbilityOpposedMult(req.attacker.max_hp, EvalBreathDefenderStat(req.defender), setting, req.curve, cfg),
    };
}

[[nodiscard]] AbilityPlanRatios EvalPartyDrainHpRatios(const AbilityScaleRequest& req, const ScaleCurveProfile& profile,
                                                       const ScalingConfig& cfg) noexcept {
    const bool phys = req.primary_axis == AbilityStatAxis::Power;
    const core::i64 atk = phys ? req.attacker.power : req.attacker.intelligence;
    const core::i64 def = phys ? EvalPhysicalDefenderStat(req.defender) : req.defender.intelligence;
    const core::i32 pct = phys ? req.skill_pwr_scaling : req.magic_int_scaling;
    return {
        .stat_mult = EvalPartyAbilityStatMult(req, atk, phys ? kSkillStatSoftCap : kMagicIntSoftCap,
                                              phys ? profile.skill_cap_pct : profile.magic_cap_pct,
                                              phys ? kSkillPwrHalfK : kMagicIntHalfK, pct, cfg),
        .opposed_mult = EvalAbilityOpposedMult(atk, def, pct, req.curve, cfg),
    };
}

[[nodiscard]] ScalingPlan BuildPartyAbilityPlan(const AbilityScaleRequest& req, ScalingPlan plan) noexcept {
    const ScalingConfig& cfg = ResolveConfig(req.config);
    const ScaleCurveProfile& profile = cfg.Curve(req.curve);
    AbilityPlanRatios ratios{};
    switch (req.category) {
    case AbilityScaleCategory::MagicAttack:
    case AbilityScaleCategory::Dragon:
        ratios.stat_mult = EvalPartyAbilityStatMult(req, req.attacker.intelligence, kMagicIntSoftCap,
                                                    profile.magic_cap_pct, kMagicIntHalfK, req.magic_int_scaling, cfg);
        ratios.opposed_mult = EvalAbilityOpposedMult(req.attacker.intelligence, req.defender.intelligence,
                                                     req.magic_int_scaling, req.curve, cfg);
        break;
    case AbilityScaleCategory::PhysicalAttack:
    case AbilityScaleCategory::HybridPhysical:
        ratios = EvalPartyPhysRatios(req, profile, cfg);
        break;
    case AbilityScaleCategory::Breath:
        ratios = EvalPartyBreathRatios(req, profile, cfg);
        break;
    case AbilityScaleCategory::DrainHp:
        ratios = EvalPartyDrainHpRatios(req, profile, cfg);
        break;
    case AbilityScaleCategory::DrainAp:
        ratios.stat_mult = EvalPartyAbilityStatMult(req, req.attacker.intelligence, kMagicIntSoftCap,
                                                    profile.magic_cap_pct * kDrainApCapScale, kMagicIntHalfK,
                                                    req.magic_int_scaling, cfg);
        ratios.opposed_mult = EvalAbilityOpposedMult(req.attacker.intelligence, req.defender.intelligence,
                                                     req.magic_int_scaling, req.curve, cfg);
        break;
    case AbilityScaleCategory::PercentHp:
        if (req.curve != ScaleCurve::Off && (req.magic_int_scaling != 0 || req.skill_pwr_scaling != 0)) {
            ratios.stat_mult = EvalPercentMult(kPercent + profile.percent_hp_bonus_pct);
        }
        break;
    default:
        break;
    }
    if (req.world_tier > kWorldTierNeutral) {
        const WorldTierProfile wt = EvalWorldTierProfile(
            req.world_tier, ResolvePartyAvgLevelForWorldTier(req.party_avg_level, 1), req.max_level, &cfg);
        ratios.stat_mult *= wt.party_offense_mult;
    }
    if (ratios.stat_mult != 1.0) {
        plan = plan.WithStatAxis(ratios.stat_mult);
    }
    if (ratios.opposed_mult != 1.0) {
        plan = plan.WithCurveEdge(ratios.opposed_mult);
    }
    return plan;
}

[[nodiscard]] double EvalBreathLevelDamping(const AbilityScaleRequest& req, double lvl_mult,
                                            const ScalingConfig& cfg) noexcept {
    if (req.enemy_base_level <= 0 || req.enemy_effective_level <= req.enemy_base_level) return 1.0;
    bool skip_level = false;
    const EnemyEncounterTier eff_tier =
        EffectiveEnemyTierForScaling(req.tier, req.is_boss, req.boss_scaling_mode, skip_level);
    if (skip_level) return 1.0;
    const double ref_base_hp = EvalEnemyReferenceStat(EnemyStatKind::Hp, req.enemy_base_level, &cfg);
    const core::i64 ref_val = std::max<core::i64>(1, std::llround(ref_base_hp));
    const double hp_lvl_mult = EvalEnemyStatLevelMult(ref_val, EnemyStatKind::Hp, req.enemy_base_level,
                                                      req.enemy_effective_level, eff_tier, &cfg);
    return hp_lvl_mult > 1.0 ? (lvl_mult / hp_lvl_mult) : 1.0;
}

struct EnemyAbilityRatioContext {
    const ScalingConfig& cfg;
    const WorldTierProfile& wt;
    double curve_offense = 1.0;
    double wt_ability = 1.0;
    double lvl_mult = 1.0;
};

[[nodiscard]] double EvalEnemyAbilityCategoryRatio(const AbilityScaleRequest& req, const EnemyAbilityRatioContext& ctx,
                                                   ScalingPlan& plan, bool& apply_party_def_div) noexcept {
    switch (req.category) {
    case AbilityScaleCategory::MagicAttack:
    case AbilityScaleCategory::Dragon: {
        const double opp_mult =
            EvalAbilityOpposedMult(req.attacker.intelligence, req.defender.intelligence, req.magic_int_scaling,
                                   req.curve, ctx.cfg, ctx.cfg.combat.enemy_magic_opposed_max_pct);
        return ctx.lvl_mult * ctx.wt_ability * ctx.curve_offense * opp_mult;
    }
    case AbilityScaleCategory::PhysicalAttack:
    case AbilityScaleCategory::HybridPhysical: {
        const core::i64 atk = req.category == AbilityScaleCategory::PhysicalAttack
                                  ? (req.attacker.power + (req.attacker.agility / kSkillAgiHalfDivisor))
                                  : EvalCompositeStat(req.attacker, req.primary_axis, req.secondary_axis);
        return EvalAbilityOpposedMult(atk, EvalPhysicalDefenderStat(req.defender), req.skill_pwr_scaling, req.curve,
                                      ctx.cfg, ctx.cfg.combat.enemy_physical_opposed_max_pct);
    }
    case AbilityScaleCategory::Breath: {
        const core::i32 setting = req.skill_pwr_scaling != 0 ? req.skill_pwr_scaling : req.magic_int_scaling;
        const double opp_mult = EvalAbilityOpposedMult(req.attacker.max_hp, EvalBreathDefenderStat(req.defender),
                                                       setting, req.curve, ctx.cfg, kPercent);
        const double hp_damp =
            (req.world_tier > kWorldTierNeutral && ctx.wt.hp_mult > 0.0) ? (ctx.wt_ability / ctx.wt.hp_mult) : 1.0;
        const double norm_mult = hp_damp * EvalBreathLevelDamping(req, ctx.lvl_mult, ctx.cfg);
        if (norm_mult != 1.0) {
            plan.base_value = SafeScale(req.value, norm_mult, 1, plan.max_ceiling);
        }
        return opp_mult;
    }
    case AbilityScaleCategory::DrainHp:
    case AbilityScaleCategory::DrainAp: {
        apply_party_def_div = false;
        if (req.world_tier > kWorldTierNeutral && ctx.wt.party_defense_mult > 0.0) {
            const double excess = std::max(0.0, (ctx.wt_ability / ctx.wt.party_defense_mult) - 1.0);
            return 1.0 + EvalHyperbolicCap(excess, ctx.cfg.combat.drain_excess_cap, ctx.cfg.combat.drain_excess_half_k);
        }
        return 1.0;
    }
    case AbilityScaleCategory::PercentHp:
    default:
        apply_party_def_div = false;
        return 1.0;
    }
}

[[nodiscard]] ScalingPlan BuildEnemyAbilityPlan(const AbilityScaleRequest& req, ScalingPlan plan) noexcept {
    const ScalingConfig& cfg = ResolveConfig(req.config);
    const ScaleCurveProfile& profile = cfg.Curve(req.curve);
    const WorldTierProfile wt =
        req.world_tier > kWorldTierNeutral
            ? EvalWorldTierProfile(req.world_tier,
                                   ResolvePartyAvgLevelForWorldTier(req.party_avg_level, req.enemy_effective_level),
                                   req.max_level, &cfg)
            : WorldTierProfile{};
    const double wt_ability = WorldTierEnemyMult(req.world_tier, req.party_avg_level, req.enemy_effective_level,
                                                 req.max_level, req.is_boss || IsBossEncounterTier(req.tier),
                                                 req.boss_scaling_mode, EnemyStatKind::Power, cfg, true);
    const double lvl_mult = EvalEnemyAbilityLevelMult(req.enemy_base_level, req.enemy_effective_level, req.is_boss,
                                                      req.tier, req.boss_scaling_mode, &cfg);
    const EnemyScalingOverride ovr = req.enemy_override.active
                                         ? req.enemy_override
                                         : ResolveEnemyScalingOverride(req.enemy_type, req.encounter_id, req.family);

    bool apply_party_def_div = true;
    const EnemyAbilityRatioContext ctx{cfg, wt, profile.enemy_stat_mult, wt_ability, lvl_mult};
    double ratio = EvalEnemyAbilityCategoryRatio(req, ctx, plan, apply_party_def_div);
    if (ovr.active && ovr.ability_mult != 1.0 && req.category != AbilityScaleCategory::PercentHp) {
        ratio *= ovr.ability_mult;
    }
    if (apply_party_def_div && req.world_tier > kWorldTierNeutral && wt.party_defense_mult > 0.0) {
        ratio /= wt.party_defense_mult;
    }
    return ratio != 1.0 ? plan.WithStatAxis(ratio) : plan;
}

[[nodiscard]] constexpr bool IsEquipmentItemSource(ItemUseSource source) noexcept {
    return source == ItemUseSource::WeaponEffect || source == ItemUseSource::ArmorEffect ||
           source == ItemUseSource::AccessoryEffect;
}

[[nodiscard]] double EvalConsumablePoolMult(const ItemScaleRequest& req, const ScaleCurveProfile& profile,
                                            const ScalingConfig& cfg) noexcept {
    const core::i64 ref_pool = req.kind == ItemEffectKind::RestoreAp ? kClassicPoolRefAp : kClassicPoolRefHp;
    double mult = 1.0;
    if (ref_pool > 0 && req.target_max_pool > ref_pool) {
        mult *= std::sqrt(static_cast<double>(req.target_max_pool) / static_cast<double>(ref_pool));
    }
    if (req.healing_int_scaling != 0) {
        mult *= EvalPercentMult(EvalBoundedStatBonusPct(req.user_int, kHealIntSoftCap, profile.heal_cap_pct,
                                                        kHealIntHalfK * kConsumableIntScaleFactor,
                                                        req.healing_int_scaling, false, req.curve, 0, 0, &cfg));
    }
    return mult;
}

[[nodiscard]] ScalingPlan BuildConsumableItemPlan(const ItemScaleRequest& req, ScalingPlan plan) noexcept {
    const ScalingConfig& cfg = ResolveConfig(req.config);
    const ScaleCurveProfile& profile = cfg.Curve(req.curve);
    const double combined_delta = EvalConsumablePoolMult(req, profile, cfg) - 1.0;
    const double wt_heal =
        EvalWorldTierProfile(req.world_tier, req.party_avg_level, req.max_level, &cfg).party_heal_mult;
    const double src_mult = IsEquipmentItemSource(req.source) ? profile.weapon_effect_mult : profile.item_effect_mult;
    if (!req.is_party || (req.healing_int_scaling == 0 && req.curve == ScaleCurve::Off)) {
        const double non_party_mult = std::max(kConsumableFloor, 1.0 + combined_delta);
        if (non_party_mult != 1.0) {
            plan = plan.WithStatAxis(non_party_mult);
        }
        if (req.is_party && wt_heal != 1.0) {
            plan = plan.WithCurveEdge(wt_heal);
        }
        return plan;
    }
    const core::i32 edge =
        ResolvePartyEdgePct(req.curve, req.healing_int_scaling, req.extra_edge_pct, req.comeback_pct, &cfg);
    const double edge_frac = edge > 0 ? EvalPercentMult(edge) : 0.0;
    const double stat_mult = std::max(kConsumableFloor, 1.0 + combined_delta + edge_frac + (src_mult - 1.0));
    plan = wt_heal != 1.0 ? plan.WithCurveEdge(wt_heal) : plan;
    if (req.kind == ItemEffectKind::HealHp) {
        const double triage_mult = EvalPercentMult(EvalTriageUrgencyPct(req.target_hp, req.target_max_pool));
        plan = triage_mult != 1.0 ? plan.WithTriage(triage_mult) : plan;
    }
    return stat_mult != 1.0 ? plan.WithStatAxis(stat_mult) : plan;
}

[[nodiscard]] OutcomeKind ResolveItemOutcomeKind(const ItemScaleRequest& req, bool absorbed_element) noexcept {
    if (absorbed_element) {
        return OutcomeKind::AbsorbedElement;
    }
    if (req.kind == ItemEffectKind::HealHp) {
        return OutcomeKind::Heal;
    }
    if (req.kind == ItemEffectKind::RestoreAp) {
        return OutcomeKind::RestoreAp;
    }
    return OutcomeKind::Damage;
}

[[nodiscard]] core::i64 ResolveRewardCeiling(const RewardScaleRequest& req) noexcept {
    if (req.kind == RewardKind::EnemyExp) {
        return kEnemyExpCap;
    }
    if (req.kind == RewardKind::EnemyCurrency) {
        return kEnemyCurrencyCap;
    }
    return req.ceiling;
}

[[nodiscard]] ScalingPlan BuildEnemyHealPlan(const HealScaleRequest& req, ScalingPlan plan) noexcept {
    const ScalingConfig& cfg = ResolveConfig(req.config);
    const double lvl_mult = EvalEnemyAbilityLevelMult(req.enemy_base_level, req.enemy_effective_level, req.is_boss,
                                                      req.tier, req.boss_scaling_mode, &cfg);
    const double wt_mult = WorldTierEnemyMult(req.world_tier, req.party_avg_level, req.enemy_effective_level,
                                              req.max_level, req.is_boss || IsBossEncounterTier(req.tier),
                                              req.boss_scaling_mode, EnemyStatKind::Power, cfg, true);
    const double curve_mult = EnemyCurveStatMult(cfg.Curve(req.curve), EnemyStatKind::Intelligence);
    const EnemyScalingOverride ovr = req.enemy_override.active
                                         ? req.enemy_override
                                         : ResolveEnemyScalingOverride(req.enemy_type, req.encounter_id, req.family);
    const double ratio = lvl_mult * wt_mult * curve_mult * (ovr.active ? ovr.heal_mult : 1.0);
    return ratio != 1.0 ? plan.WithStatAxis(ratio) : plan;
}

[[nodiscard]] ScalingPlan BuildPartyHealPlan(const HealScaleRequest& req, bool restore_ap, ScalingPlan plan) noexcept {
    if (req.healing_int_scaling == 0 && req.world_tier <= kWorldTierNeutral) {
        return plan;
    }
    const ScalingConfig& cfg = ResolveConfig(req.config);
    const double bonus_mult =
        req.healing_int_scaling != 0
            ? EvalPercentMult(EvalBoundedStatBonusPct(
                  req.caster_int, kHealIntSoftCap, cfg.Curve(req.curve).heal_cap_pct, kHealIntHalfK,
                  req.healing_int_scaling, true, req.curve, req.extra_edge_pct, req.comeback_pct, &cfg))
            : 1.0;
    const double wt_heal =
        EvalWorldTierProfile(req.world_tier, req.party_avg_level, req.max_level, &cfg).party_heal_mult;
    plan = bonus_mult != 1.0 ? plan.WithStatAxis(bonus_mult) : plan;
    plan = wt_heal != 1.0 ? plan.WithCurveEdge(wt_heal) : plan;
    if (req.value > 0 && !restore_ap && req.allow_triage && req.healing_int_scaling != 0) {
        const double triage_mult = EvalPercentMult(EvalTriageUrgencyPct(req.target_hp, req.target_max_hp));
        plan = triage_mult != 1.0 ? plan.WithTriage(triage_mult) : plan;
    }
    return plan;
}

[[nodiscard]] ScalingPlan BuildDamageItemPlan(const ItemScaleRequest& req, ScalingPlan plan) noexcept {
    if (req.value < 0) {
        return plan;
    }
    const ScalingConfig& cfg = ResolveConfig(req.config);
    const ScaleCurveProfile& profile = cfg.Curve(req.curve);
    const double src_mult = IsEquipmentItemSource(req.source) ? profile.weapon_effect_mult : profile.item_effect_mult;
    const core::i64 atk_stat =
        req.source == ItemUseSource::WeaponEffect ? std::max(req.user_int, req.user_pwr / 2) : req.user_int;
    double stat_mult = EvalEnemyAbilityLevelMult(req.enemy_base_level, req.enemy_effective_level, req.is_boss, req.tier,
                                                 req.boss_scaling_mode, &cfg);
    if (req.magic_int_scaling != 0) {
        stat_mult *= EvalPercentMult(EvalBoundedStatBonusPct(atk_stat, kMagicIntSoftCap, profile.magic_cap_pct,
                                                             kMagicIntHalfK, req.magic_int_scaling, req.is_party,
                                                             req.curve, req.extra_edge_pct, req.comeback_pct, &cfg));
    }
    if (req.is_party && (req.magic_int_scaling != 0 || req.curve != ScaleCurve::Off)) {
        stat_mult *= src_mult;
    }
    if (req.world_tier > kWorldTierNeutral) {
        const WorldTierProfile wt = EvalWorldTierProfile(
            req.world_tier, ResolvePartyAvgLevelForWorldTier(req.party_avg_level, req.enemy_effective_level),
            req.max_level, &cfg);
        stat_mult *= req.is_party ? wt.party_offense_mult : (wt.ability_mult / std::max(0.1, wt.party_defense_mult));
    }
    const double opposed_mult =
        EvalAbilityOpposedMult(atk_stat, req.defender_int, req.magic_int_scaling, req.curve, cfg);
    plan = stat_mult != 1.0 ? plan.WithStatAxis(stat_mult) : plan;
    return opposed_mult != 1.0 ? plan.WithCurveEdge(opposed_mult) : plan;
}

[[nodiscard]] double EvalEnemyRewardBaseMult(const RewardScaleRequest& req, bool is_exp, bool level_changed,
                                             const ScalingConfig& cfg) noexcept {
    double base_mult = cfg.Curve(req.curve).enemy_reward_mult;
    if (level_changed) {
        base_mult *= EvalLevelRatio(req.effective_level, req.base_level,
                                    is_exp ? cfg.combat.enemy_exp_exp : cfg.combat.enemy_currency_exp, &cfg);
        if (req.effective_level > req.base_level) {
            const core::i32 reward_edge =
                std::min(kPartyEdgeMaxPct + std::max<core::i32>(0, req.extra_edge_pct), kPartyEdgeHardCapPct);
            base_mult *= EvalPercentMult(kPercent + reward_edge);
        }
    }
    if (req.world_tier != kWorldTierNeutral) {
        const WorldTierProfile p = EvalWorldTierProfile(
            req.world_tier, ResolvePartyAvgLevelForWorldTier(req.party_avg_level, req.effective_level), req.max_level,
            &cfg);
        base_mult *= is_exp ? p.exp_mult : p.currency_mult;
    }
    return base_mult;
}

[[nodiscard]] ScalingPlan BuildEnemyRewardPlan(const RewardScaleRequest& req, ScalingPlan plan) noexcept {
    if (req.tier == EnemyEncounterTier::ScriptedEvent) {
        return plan;
    }
    const ScalingConfig& cfg = ResolveConfig(req.config);
    const EnemyScalingOverride ovr = req.enemy_override.active
                                         ? req.enemy_override
                                         : ResolveEnemyScalingOverride(req.enemy_type, req.encounter_id, req.family);
    bool skip_level = false;
    const EnemyEncounterTier eff_tier =
        EffectiveEnemyTierForScaling(req.tier, req.is_boss, req.boss_scaling_mode, skip_level);
    const bool is_exp = req.kind == RewardKind::EnemyExp;
    const bool is_boss = IsBossScaledTarget(req.is_boss, eff_tier, req.tier);
    const bool level_changed = HasLevelChanged(skip_level, req.base_level, req.effective_level);
    if (!level_changed && req.world_tier == kWorldTierNeutral && !ovr.active) {
        return plan;
    }
    double base_mult = EvalEnemyRewardBaseMult(req, is_exp, level_changed, cfg);
    if (ovr.active) {
        base_mult *= is_exp ? ovr.exp_mult : ovr.currency_mult;
    }
    plan = base_mult != 1.0 ? plan.WithBaseTier(base_mult) : plan;
    const bool apply_boss_bonus =
        is_boss && req.boss_scaling_mode == kBossScalingTiered && (level_changed || req.world_tier > kWorldTierNeutral);
    return apply_boss_bonus ? plan.WithDifficultyBonus(EvalPercentMult(kPercent + cfg.combat.boss_reward_bonus_pct))
                            : plan;
}
} // namespace

const ScalingConfig& ResolveConfig(const ScalingConfig* cfg) noexcept {
    return cfg != nullptr ? *cfg : s_active_scaling_config;
}

double EvalEnemyAbilityLevelMult(int base_level, int effective_level, bool is_boss, EnemyEncounterTier tier,
                                 int boss_scaling_mode, const ScalingConfig* cfg) noexcept {
    if (base_level <= 0 || effective_level <= 0 || effective_level == base_level) {
        return 1.0;
    }
    bool skip_level = false;
    const EnemyEncounterTier eff_tier = EffectiveEnemyTierForScaling(tier, is_boss, boss_scaling_mode, skip_level);
    const ScalingConfig& resolved = ResolveConfig(cfg);
    return skip_level ? 1.0 : EvalLevelRatio(effective_level, base_level, resolved.Tier(eff_tier).ability, &resolved);
}

core::i64 ScalingSystem::ResolveOnce(const ScalingPlan& plan) noexcept {
    if (plan.base_value == 0 && plan.flat_bonus == 0) {
        return 0;
    }
    const bool negative = plan.base_value < 0;
    const core::i64 ceiling = plan.max_ceiling > 0 ? plan.max_ceiling : kDamageCapUncapped;
    const auto abs_base = static_cast<double>(AbsClamped(plan.base_value, ceiling));
    const bool immune = (plan.stat_ratio_mult == 0.0) || (plan.curve_edge_mult == 0.0) ||
                        (plan.formation_mult == 0.0) || (plan.elemental_mult == 0.0) || (plan.triage_mult == 0.0);
    constexpr double kMinCombatModFloor = 0.25;
    const double combat_raw = 1.0 + (plan.stat_ratio_mult - 1.0) + (plan.curve_edge_mult - 1.0) +
                              (plan.formation_mult - 1.0) + (plan.elemental_mult - 1.0) + (plan.triage_mult - 1.0);
    const bool is_combat = plan.outcome == OutcomeKind::Damage || plan.outcome == OutcomeKind::Heal ||
                           plan.outcome == OutcomeKind::RestoreAp;
    const double combat_mult =
        immune ? 0.0 : (is_combat ? std::max(kMinCombatModFloor, combat_raw) : std::max(0.0, combat_raw));
    const double macro_mult =
        plan.base_tier_mult * plan.boss_pressure_mult * plan.difficulty_bonus_mult * plan.economy_curve_mult;
    const double product =
        (abs_base * macro_mult * combat_mult * plan.crit_mult) + static_cast<double>(plan.flat_bonus);
    if (!std::isfinite(product) || product <= 0.0) {
        return 0;
    }
    if (product >= static_cast<double>(ceiling)) {
        return negative ? -ceiling : ceiling;
    }
    const core::i64 rounded = ClampResult(std::llround(product), plan.min_floor, ceiling);
    return negative ? -rounded : rounded;
}

// 1. SafeScale: single overflow/NaN/Inf-safe multiply-round-clamp primitive.
core::i64 SafeScale(core::i64 value, double factor, core::i64 min_floor, core::i64 max_ceiling) noexcept {
    if (value <= 0) {
        return value;
    }
    if (std::isnan(factor) || factor <= 0.0) {
        return std::clamp<core::i64>(0, min_floor, max_ceiling);
    }
    if (!std::isfinite(factor)) {
        return max_ceiling;
    }
    const double scaled = static_cast<double>(value) * factor;
    if (!std::isfinite(scaled) || scaled >= static_cast<double>(max_ceiling)) {
        return max_ceiling;
    }
    if (scaled <= static_cast<double>(min_floor)) {
        return min_floor;
    }
    return std::clamp<core::i64>(static_cast<core::i64>(std::llround(scaled)), min_floor, max_ceiling);
}

// 2. EvalLevelRatio: single compressed level-scaling ratio primitive.
double EvalLevelRatio(int target_level, int base_level, double exponent, const ScalingConfig* config) noexcept {
    if (target_level <= 0 || base_level <= 0 || target_level == base_level) {
        return 1.0;
    }
    const ScalingConfig& cfg = ResolveConfig(config);
    const double ratio = cfg.EffectiveGrowthLevel(static_cast<double>(target_level)) /
                         cfg.EffectiveGrowthLevel(static_cast<double>(base_level));
    const double factor = std::pow(ratio, exponent);
    return (std::isfinite(factor) && factor > 0.0) ? factor : 1.0;
}

// 3. EvalHyperbolicBonus: single smooth bounded S / (S + K) bonus primitive.
double EvalHyperbolicBonus(double stat, double max_bonus_pct, double half_k, core::i32 slider_pct) noexcept {
    if (stat <= 0.0 || max_bonus_pct <= 0.0 || half_k <= 0.0 || slider_pct == 0 || !std::isfinite(stat)) {
        return 0.0;
    }
    const double mag = std::min(std::abs(static_cast<double>(slider_pct)) / static_cast<double>(kPercent),
                                kMaxSettingFactorForHyperbolic);
    return EvalHyperbolicCap(stat, max_bonus_pct, half_k) * mag;
}

// 4. EvalOpposedRatio: single symmetric anchored ((atk + A) / (def + A))^w primitive.
core::i64 EvalOpposedRatio(double atk, double def, core::i32 slider_pct, core::i64 min_pct,
                           core::i64 max_pct) noexcept {
    if (slider_pct == 0 || atk <= 0.0 || def <= 0.0 || !std::isfinite(atk) || !std::isfinite(def)) {
        return kPercent;
    }
    const auto anchor = static_cast<double>(kOpposedAnchor);
    const double ratio = (atk + anchor) / (def + anchor);
    const double mag = std::min(1.0, std::abs(static_cast<double>(slider_pct)) / kOpposedStrengthDivisor);
    const double weighted = std::pow(ratio, slider_pct > 0 ? mag : -mag);
    if (!std::isfinite(weighted) || weighted <= 0.0) {
        return kPercent;
    }
    return ScalingSystem::ClampResult(std::llround(weighted * static_cast<double>(kPercent)), min_pct, max_pct);
}

const ScalingConfig& ActiveScalingConfig() noexcept {
    return s_active_scaling_config;
}

void SetActiveScalingConfig(const ScalingConfig& config) noexcept {
    s_active_scaling_config = config;
}

void ResetActiveScalingConfig() noexcept {
    s_active_scaling_config = DefaultScalingConfig();
}

void SetGlobalEnemyScalingOverride(const EnemyScalingOverride& override_cfg) noexcept {
    EnemyScalingOverride entry = override_cfg;
    entry.active = true;
    s_global_enemy_override = entry;
    s_has_enemy_overrides.store(true, std::memory_order_release);
}

void SetEnemyTypeScalingOverride(core::u8 enemy_type, const EnemyScalingOverride& override_cfg) noexcept {
    EnemyScalingOverride entry = override_cfg;
    entry.active = true;
    s_enemy_type_overrides[enemy_type] = entry;
    s_has_enemy_overrides.store(true, std::memory_order_release);
}

void SetEncounterScalingOverride(int encounter_id, const EnemyScalingOverride& override_cfg) noexcept {
    if (encounter_id < 0 || static_cast<core::usize>(encounter_id) >= kEncounterOverrideSlots) {
        return;
    }
    EnemyScalingOverride entry = override_cfg;
    entry.active = true;
    s_encounter_overrides[static_cast<core::usize>(encounter_id)] = entry;
    s_has_enemy_overrides.store(true, std::memory_order_release);
}

void SetFamilyScalingOverride(EnemyFamily family, const EnemyScalingOverride& override_cfg) noexcept {
    const auto idx = static_cast<core::usize>(family);
    if (family == EnemyFamily::None || idx >= kFamilyOverrideSlots) {
        return;
    }
    EnemyScalingOverride entry = override_cfg;
    entry.active = true;
    s_family_overrides[idx] = entry;
    s_has_enemy_overrides.store(true, std::memory_order_release);
}

void ResetEnemyScalingOverrides() noexcept {
    s_global_enemy_override = EnemyScalingOverride{};
    s_enemy_type_overrides.fill(EnemyScalingOverride{});
    s_encounter_overrides.fill(EnemyScalingOverride{});
    s_family_overrides.fill(EnemyScalingOverride{});
    s_has_enemy_overrides.store(false, std::memory_order_release);
}

EnemyScalingOverride ResolveEnemyScalingOverride(int enemy_type, int encounter_id, EnemyFamily family) noexcept {
    EnemyScalingOverride combined{};
    if (!s_has_enemy_overrides.load(std::memory_order_acquire)) {
        return combined;
    }
    combined.Compose(s_global_enemy_override);
    const auto fam_idx = static_cast<core::usize>(family);
    if (family != EnemyFamily::None && fam_idx < kFamilyOverrideSlots) {
        combined.Compose(s_family_overrides[fam_idx]);
    }
    if (enemy_type >= 0 && static_cast<core::usize>(enemy_type) < kEnemyTypeOverrideSlots) {
        combined.Compose(s_enemy_type_overrides[static_cast<core::usize>(enemy_type)]);
    }
    if (encounter_id >= 0 && static_cast<core::usize>(encounter_id) < kEncounterOverrideSlots) {
        combined.Compose(s_encounter_overrides[static_cast<core::usize>(encounter_id)]);
    }
    return combined;
}

// 5. EvalWorldTierProfile: single closed-form base^t struct governing both enemies and party.
WorldTierProfile EvalWorldTierProfile(int raw_tier, int party_avg_level, int max_level,
                                      const ScalingConfig* config) noexcept {
    const ScalingConfig& cfg = ResolveConfig(config);
    const DragonTierTuning& dt = cfg.dragon_tier;
    const int max_t = std::clamp(dt.max_tier, 1, kWorldTierMax);
    const int t = std::clamp(raw_tier, kWorldTierMin, max_t);
    if (t == kWorldTierNeutral) {
        return WorldTierProfile{};
    }
    const auto e = static_cast<double>(t);
    const double pressure = EvalDragonTrialProgression(t, party_avg_level, max_level, cfg);
    const double sqrt_pressure = std::sqrt(pressure);
    const auto growth_bonus =
        static_cast<core::i32>(std::llround((std::pow(dt.party_growth_base, e) - 1.0) * static_cast<double>(kPercent)));
    const auto crit_bonus = static_cast<core::i32>(std::llround(dt.party_crit_pct_per_tier * e));
    const int pack_div = std::max(1, dt.pack_divisor);
    return WorldTierProfile{
        .tier = t,
        .enemy_level_bias = EvalWorldTierLevelBias(t, party_avg_level),
        .hp_mult = std::pow(dt.hp_base, e) * pressure,
        .ap_mult = std::pow(dt.ap_base, e) * sqrt_pressure,
        .core_mult = std::pow(dt.core_base, e) * sqrt_pressure,
        .def_mult = std::pow(dt.def_base, e),
        .agi_mult = std::pow(dt.agi_base, e),
        .ability_mult = std::pow(dt.ability_base, e) * sqrt_pressure,
        .exp_mult = std::pow(dt.exp_base, e),
        .currency_mult = std::pow(dt.currency_base, e),
        .pack_delta = t / pack_div,
        .rate_bonus_pct = t * dt.rate_bonus_per_tier,
        .party_offense_mult = std::pow(dt.party_offense_base, e),
        .party_defense_mult = std::pow(dt.party_defense_base, e),
        .party_heal_mult = std::pow(dt.party_heal_base, e),
        .party_growth_bonus_pct = growth_bonus,
        .party_buff_bonus_pct = dt.party_buff_pct_per_tier * e,
        .party_crit_bonus_pct = crit_bonus,
        .party_agi_mult = std::pow(dt.party_agi_base, e),
        .party_ap_cost_mult = std::pow(dt.party_ap_cost_base, e),
    };
}

core::i64 ScalePlayerLevelUpGain(core::i64 gain, ScaleCurve curve, int world_tier,
                                 const ScalingConfig* config) noexcept {
    if (gain <= 0) {
        return gain;
    }
    const ScalingConfig& cfg = ResolveConfig(config);
    const core::i32 dt_bonus = EvalWorldTierProfile(world_tier, 1, kMaxLevelClassic, &cfg).party_growth_bonus_pct;
    const core::i32 pct = cfg.Curve(curve).player_growth_pct + dt_bonus;
    if (pct <= kPercent) {
        return gain;
    }
    return SafeScale(gain, EvalPercentMult(pct), gain, std::numeric_limits<core::i64>::max() / kStatCapDivisor);
}

core::i64 EvalEffectiveStat(core::i64 raw, core::i64 soft_cap, ScaleCurve curve, const ScalingConfig* config) noexcept {
    if (raw <= 0) {
        return 0;
    }
    if (curve == ScaleCurve::Off) {
        return SoftCap(raw, soft_cap);
    }
    if (soft_cap <= 0 || raw <= soft_cap) {
        return raw;
    }
    const double cap = static_cast<double>(soft_cap);
    const double tail_k = ResolveConfig(config).Curve(curve).stat_tail_k;
    const double curved = cap * (1.0 + (tail_k * std::log(1.0 + ((static_cast<double>(raw) - cap) / cap))));
    constexpr core::i64 kMaxSafeStat = std::numeric_limits<core::i64>::max() / kStatCapDivisor;
    if (!std::isfinite(curved) || curved >= static_cast<double>(kMaxSafeStat)) {
        return kMaxSafeStat;
    }
    return std::max<core::i64>(soft_cap, std::llround(curved));
}

ScalingPlan ScalingSystem::BuildEconomyPlan(const EconomyScaleRequest& req) noexcept {
    const core::i64 ceiling =
        (req.kind == EconomyKind::ApCost || req.kind == EconomyKind::DragonApCost) ? kApCostCeiling : req.ceiling;
    ScalingPlan plan{
        .base_value = req.value,
        .outcome = OutcomeKind::Economy,
        .is_party = true,
        .min_floor = 0,
        .max_ceiling = ceiling,
    };
    if (req.value <= 0) {
        return plan;
    }
    if (req.percent <= 0 || !std::isfinite(req.curve_mult) || req.curve_mult <= 0.0) {
        return plan.WithClamp(0, 0).WithBaseTier(0.0);
    }
    if (req.percent != kPercent) {
        plan = plan.WithStatAxis(EvalPercentMult(req.percent));
    }
    if (req.curve_mult != 1.0) {
        plan = plan.WithEconomyCurve(req.curve_mult);
    }
    return plan.WithClamp(1, ceiling);
}

core::i64 ScaleEconomyPrice(const EconomyScaleRequest& req) noexcept {
    return (req.value <= 0 || (req.percent == kPercent && req.curve_mult == 1.0))
               ? req.value
               : ScalingSystem::ResolveOnce(ScalingSystem::BuildEconomyPlan(req));
}

ScalingPlan ScalingSystem::BuildAbilityPlan(const AbilityScaleRequest& req, bool absorbed_element) noexcept {
    ScalingPlan plan{
        .base_value = req.value,
        .outcome = absorbed_element ? OutcomeKind::AbsorbedElement : OutcomeKind::Damage,
        .is_party = req.is_party,
        .enemy_stats_scaled = !req.is_party,
        .min_floor = req.value == 0 ? 0 : 1,
        .max_ceiling = req.cap > 0 ? req.cap : kDamageCapUncapped,
    };
    if (absorbed_element || req.value <= 0 || (!req.is_party && req.tier == EnemyEncounterTier::ScriptedEvent)) {
        return plan;
    }
    return req.is_party ? BuildPartyAbilityPlan(req, plan) : BuildEnemyAbilityPlan(req, plan);
}

ScalingPlan ScalingSystem::BuildHealPlan(const HealScaleRequest& req, bool restore_ap) noexcept {
    ScalingPlan plan{
        .base_value = req.value,
        .outcome = restore_ap ? OutcomeKind::RestoreAp : OutcomeKind::Heal,
        .is_party = req.is_party,
        .enemy_stats_scaled = !req.is_party,
        .min_floor = req.value == 0 ? 0 : 1,
        .max_ceiling = req.cap > 0 ? req.cap : kDamageCapUncapped,
    };
    if (req.value == 0 || (!req.is_party && req.tier == EnemyEncounterTier::ScriptedEvent)) {
        return plan;
    }
    return req.is_party ? BuildPartyHealPlan(req, restore_ap, plan) : BuildEnemyHealPlan(req, plan);
}

ScalingPlan ScalingSystem::BuildItemPlan(const ItemScaleRequest& req, bool absorbed_element) noexcept {
    ScalingPlan plan{
        .base_value = req.value,
        .outcome = ResolveItemOutcomeKind(req, absorbed_element),
        .is_party = req.is_party,
        .enemy_stats_scaled = !req.is_party,
        .min_floor = req.value == 0 ? 0 : 1,
        .max_ceiling = req.cap > 0 ? req.cap : kDamageCapUncapped,
    };
    if (absorbed_element || req.value == 0) {
        return plan;
    }
    return req.kind != ItemEffectKind::Damage ? BuildConsumableItemPlan(req, plan) : BuildDamageItemPlan(req, plan);
}

ScalingPlan ScalingSystem::BuildRewardPlan(const RewardScaleRequest& req) noexcept {
    ScalingPlan plan{
        .base_value = req.value,
        .outcome = OutcomeKind::Reward,
        .is_party = true,
        .min_floor = req.value == 0 ? 0 : 1,
        .max_ceiling = ResolveRewardCeiling(req),
    };
    if (req.value <= 0) {
        return plan;
    }
    if (req.kind != RewardKind::EnemyExp && req.kind != RewardKind::EnemyCurrency) {
        const double factor_mult =
            req.kind == RewardKind::ExpShare ? EvalPercentMult(req.factor) : static_cast<double>(req.factor);
        return factor_mult != 1.0 ? plan.WithBaseTier(factor_mult) : plan;
    }
    return BuildEnemyRewardPlan(req, plan);
}

double EvalEnemyReferenceStat(EnemyStatKind kind, int level, const ScalingConfig* config) noexcept {
    const ScalingConfig& cfg = ResolveConfig(config);
    const EnemyReferenceTuning& ref = cfg.enemy_reference;
    const double g = cfg.EffectiveGrowthLevel(static_cast<double>(std::max(1, level)));
    const double mid_base = ref.linear_max_level + kEnemyLevelAnchor;
    switch (kind) {
    case EnemyStatKind::Hp:
        return ref.hp_coeff * std::pow(g, ref.hp_exp);
    case EnemyStatKind::Ap:
        return ref.ap_coeff * std::pow(g, ref.ap_exp);
    case EnemyStatKind::Power:
        return g <= mid_base ? (ref.pwr_low_slope * g)
                             : ((ref.pwr_low_slope * mid_base) + (ref.pwr_high_slope * (g - mid_base)));
    case EnemyStatKind::Defense:
        return ref.def_slope * g;
    case EnemyStatKind::Agility:
        return ref.agi_slope * g;
    case EnemyStatKind::Intelligence:
        return ref.int_coeff * std::pow(g, ref.int_exp);
    default:
        return g;
    }
}

double EvalEnemyStatLevelMult(core::i64 value, EnemyStatKind kind, int base_level, int effective_level,
                              EnemyEncounterTier eff_tier, const ScalingConfig* config) noexcept {
    if (value <= 0 || base_level <= 0 || effective_level <= 0 || effective_level == base_level) {
        return 1.0;
    }
    const ScalingConfig& cfg = ResolveConfig(config);
    double level_mult = EvalLevelRatio(effective_level, base_level, cfg.StatExponent(kind, eff_tier), &cfg);
    if (effective_level > base_level) {
        const double ref_base = EvalEnemyReferenceStat(kind, base_level, &cfg);
        const double ref_eff = EvalEnemyReferenceStat(kind, effective_level, &cfg);
        if (ref_base > 0.0 && ref_eff > ref_base) {
            const double archetype = std::clamp(static_cast<double>(value) / ref_base,
                                                cfg.enemy_reference.archetype_min, cfg.enemy_reference.archetype_max);
            double baseline_mult = (archetype * ref_eff) / static_cast<double>(value);
            if (IsBossEncounterTier(eff_tier)) {
                const double norm_ratio = EvalLevelRatio(effective_level, base_level,
                                                         cfg.StatExponent(kind, EnemyEncounterTier::Normal), &cfg);
                if (norm_ratio > 0.0) {
                    baseline_mult *= (level_mult / norm_ratio);
                }
            }
            level_mult = std::max(level_mult, baseline_mult);
        }
    }
    return level_mult;
}

ScalingPlan ScalingSystem::BuildEnemyStatPlan(const EnemyStatScaleRequest& req) noexcept {
    const core::i64 stat_cap = EnemyStatCap(req.kind);
    ScalingPlan plan{
        .base_value = req.value,
        .outcome = OutcomeKind::Stat,
        .is_party = false,
        .enemy_stats_scaled = false,
        .min_floor = req.value == 0 ? 0 : 1,
        .max_ceiling = req.at_sentinel ? std::max(stat_cap, req.value) : stat_cap,
    };
    if (req.at_sentinel || req.value <= 0 || req.tier == EnemyEncounterTier::ScriptedEvent) {
        return plan;
    }
    const ScalingConfig& cfg = ResolveConfig(req.config);
    const EnemyScalingOverride ovr = req.enemy_override.active
                                         ? req.enemy_override
                                         : ResolveEnemyScalingOverride(req.enemy_type, req.encounter_id, req.family);
    bool skip_level = false;
    const EnemyEncounterTier eff_tier =
        EffectiveEnemyTierForScaling(req.tier, req.is_boss, req.boss_scaling_mode, skip_level);
    const bool is_boss = IsBossScaledTarget(req.is_boss, eff_tier, req.tier);
    const bool level_changed = HasLevelChanged(skip_level, req.base_level, req.effective_level);
    if (!level_changed && req.world_tier == kWorldTierNeutral && req.curve == ScaleCurve::Off && !ovr.active) {
        return plan;
    }
    const ScaleCurveProfile& profile = cfg.Curve(req.curve);
    double base_mult = EnemyCurveStatMult(profile, req.kind);
    if (level_changed) {
        base_mult *= EvalEnemyStatLevelMult(req.value, req.kind, req.base_level, req.effective_level, eff_tier, &cfg);
    }
    if (req.world_tier != kWorldTierNeutral) {
        base_mult *= WorldTierEnemyMult(req.world_tier, req.party_avg_level, req.effective_level, req.max_level,
                                        is_boss, req.boss_scaling_mode, req.kind, cfg);
    }
    if (ovr.active) {
        base_mult *= ovr.StatMult(req.kind);
    }
    plan = base_mult != 1.0 ? plan.WithBaseTier(base_mult) : plan;
    double total_mult = base_mult;
    if (WantsBossPressure(is_boss, level_changed, req.world_tier, req.curve, req.kind)) {
        const double pressure = profile.boss_pressure_mult;
        if (pressure > 1.0) {
            plan = plan.WithBossPressure(pressure);
            total_mult *= pressure;
        }
    }
    if (req.value > 0 && total_mult >= cfg.combat.tiny_stat_bump_threshold && plan.max_ceiling > req.value) {
        plan.min_floor = std::max(plan.min_floor, std::min(plan.max_ceiling, req.value + 1));
    }
    return plan;
}

core::u32 EvalPostTableExp(int row_index, int vanilla_rows, core::u64 base, core::u64 step, core::u64 ceiling,
                           ScaleCurve curve, const ScalingConfig* config) noexcept {
    const auto k = static_cast<core::u64>(std::max(0, row_index - (vanilla_rows - 1)));
    const core::u64 max_u32 = std::min<core::u64>(ceiling, UINT32_MAX);
    if (curve == ScaleCurve::Off) {
        if (step > 0U && k > (ceiling > base ? (ceiling - base) / step : 0U)) {
            return static_cast<core::u32>(max_u32);
        }
        return static_cast<core::u32>(std::min<core::u64>({base + (step * k), max_u32}));
    }
    const double exp = ResolveConfig(config).Curve(curve).post_table_exp;
    const double total =
        static_cast<double>(base) + (static_cast<double>(step) * std::pow(static_cast<double>(k), exp));
    const double limit = static_cast<double>(max_u32);
    if (!std::isfinite(total) || total >= limit) {
        return static_cast<core::u32>(max_u32);
    }
    return static_cast<core::u32>(std::max(0.0, std::round(total)));
}

core::i64 EvalFormationCurveBonusPct(int formation, int slot, bool is_party, FormationBonusKind kind, ScaleCurve curve,
                                     const ScalingConfig* config) noexcept {
    if (!is_party || curve == ScaleCurve::Off) {
        return kPercent;
    }
    const core::i32 syn = ResolveConfig(config).Curve(curve).formation_synergy_pct;
    return syn <= 0 ? kPercent : (kPercent + EvalFormationBonusDelta(formation, slot, kind, syn));
}

core::i64 ScaleElementResistanceRate(core::i64 rate, core::u16 element_mask, bool is_party_target, bool is_boss_target,
                                     ScaleCurve curve, const ScalingConfig* config) noexcept {
    constexpr core::u16 kStatusBitsMask = 0x3F00U;
    constexpr core::i64 kMaxElemRate = 255;
    if (curve == ScaleCurve::Off || rate <= 0) {
        return rate;
    }
    const ScaleCurveProfile& profile = ResolveConfig(config).Curve(curve);
    if ((element_mask & kStatusBitsMask) != 0U) {
        const core::i32 shift = profile.status_resist_shift_pct;
        if (shift == 0) {
            return rate;
        }
        if (is_party_target) {
            return std::clamp<core::i64>(rate - shift, 1, kPercent);
        }
        if (is_boss_target) {
            return rate;
        }
        return std::clamp<core::i64>(rate + shift, 1, kPercent);
    }
    if (is_party_target) {
        return rate;
    }
    if (rate > kPercent && profile.weakness_mult > 1.0) {
        const core::i64 pct = std::llround(profile.weakness_mult * static_cast<double>(kPercent));
        return ScalePercentRoundPositive(rate, pct, kMaxElemRate);
    }
    if (rate < kPercent && profile.resistance_pen_pct > 0) {
        return std::min<core::i64>(kPercent, rate + profile.resistance_pen_pct);
    }
    return rate;
}

core::i64 EvalElementalPropertyScalePct(core::i64 element_dmg_mod, bool is_party_attacker, bool is_undead_target,
                                        bool is_dragon_action, ScaleCurve curve, const ScalingConfig* config) noexcept {
    constexpr core::i64 kWeakBonusCapPct = 160;
    constexpr core::i64 kUndeadHolyBonusPct = 8;
    constexpr core::i64 kDragonSynergyPct = 6;
    if (!is_party_attacker || curve == ScaleCurve::Off || element_dmg_mod <= 0) {
        return kPercent;
    }
    const ScaleCurveProfile& profile = ResolveConfig(config).Curve(curve);
    core::i64 mult_pct = kPercent;
    if (element_dmg_mod > kPercent && profile.weakness_mult > 1.0) {
        mult_pct = SafeScale(kPercent, profile.weakness_mult, kPercent, kWeakBonusCapPct);
    } else if (element_dmg_mod < kPercent && profile.resistance_pen_pct > 0) {
        mult_pct += profile.resistance_pen_pct;
    }
    if (is_undead_target && profile.weakness_mult > 1.0) {
        mult_pct += kUndeadHolyBonusPct;
    }
    if (is_dragon_action && profile.formation_synergy_pct > 0) {
        mult_pct += kDragonSynergyPct;
    }
    return mult_pct;
}

} // namespace sim::scaling
