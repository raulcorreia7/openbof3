#include "formulas_internal.hpp"

#include <algorithm>
#include <cmath>
#include <limits>

namespace sim::scaling {

core::i32 EvalComebackBonusPct(core::i64 hp, core::i64 max_hp, bool is_party, ScaleCurve curve,
                               const ScalingConfig* config) noexcept {
    if (!is_party || max_hp <= 0 || hp <= 0 || hp * kComebackHpThresholdDivisor > max_hp) {
        return 0;
    }
    const core::i32 peak = ResolveConfig(config).Curve(curve).comeback_peak_pct;
    if (peak <= 0) {
        return 0;
    }
    const double deficit = 1.0 - ((4.0 * static_cast<double>(hp)) / static_cast<double>(max_hp));
    return static_cast<core::i32>(std::llround(static_cast<double>(peak) * deficit * deficit));
}

core::i64 EvalPhysicalHitChancePct(const HitChanceRequest& req) noexcept {
    const ScaleCurveProfile& profile = ResolveConfig(req.config).Curve(req.curve);
    const core::i64 base = std::clamp<core::i64>(req.raw_accuracy, 1, kPercent);
    const double agi_sum = static_cast<double>(std::max<core::i64>(0, req.atk_agi)) +
                           static_cast<double>(std::max<core::i64>(0, req.def_agi)) + kHitEvadeAgiAnchor;
    const core::i64 agi_delta = std::llround(kHitAgiScale * profile.stat_leverage_mult *
                                             static_cast<double>(req.atk_agi - req.def_agi) / agi_sum);
    const core::i64 lvl_delta = (req.atk_level > 0 && req.def_level > 0)
                                    ? std::clamp<core::i64>((req.atk_level - req.def_level) / kHitLevelStepDivisor,
                                                            -kHitLevelDeltaLimit, kHitLevelDeltaLimit)
                                    : 0;
    const core::i64 def_eva_pen =
        std::min<core::i64>(kHitEvasionPenaltyCap, std::max<core::i64>(0, req.def_evasion) / 2);
    core::i64 bonus = 0;
    if (req.is_party_attacker) {
        core::i64 rng_bonus = 0;
        if (req.lucky_rng) {
            rng_bonus = kHitLuckyBonusPct;
        } else if (req.modern_rng) {
            rng_bonus = kHitSmoothBonusPct;
        }
        bonus = profile.hit_evade_bias_pct + rng_bonus;
    }
    const core::i64 raw =
        std::clamp<core::i64>(base + agi_delta + lvl_delta - def_eva_pen + bonus, kHitMinPct, kPercent);
    return (req.is_party_attacker && (req.modern_rng || req.lucky_rng)) ? EvalTrueHitAboveHalf(raw) : raw;
}

core::i64 EvalPhysicalEvadeChancePct(const EvadeChanceRequest& req) noexcept {
    const ScaleCurveProfile& profile = ResolveConfig(req.config).Curve(req.curve);
    const core::i64 base = std::clamp<core::i64>(req.raw_evasion, 0, kPercent);
    const double agi_sum = static_cast<double>(std::max<core::i64>(0, req.def_agi)) +
                           static_cast<double>(std::max<core::i64>(0, req.atk_agi)) + kHitEvadeAgiAnchor;
    const core::i64 agi_delta = std::llround(kEvadeAgiScale * profile.stat_leverage_mult *
                                             static_cast<double>(req.def_agi - req.atk_agi) / agi_sum);
    const core::i64 acc_gap =
        (req.atk_accuracy > 0 && req.atk_accuracy < kPercent) ? ((kPercent - req.atk_accuracy) / 2) : 0;
    core::i64 bonus = 0;
    if (req.is_party_defender) {
        core::i64 rng_bonus = 0;
        if (req.lucky_rng) {
            rng_bonus = kEvadeLuckyBonusPct;
        } else if (req.modern_rng) {
            rng_bonus = kEvadeSmoothBonusPct;
        }
        bonus = profile.hit_evade_bias_pct + rng_bonus;
    }
    const core::i64 floor_eva = base > 0 ? std::max<core::i64>(1, base / 2) : 0;
    return std::clamp<core::i64>(base + agi_delta + acc_gap + bonus, floor_eva, kEvadeMaxPct);
}

core::i64 EvalStatusAbilityHitChancePct(const StatusHitRequest& req) noexcept {
    if (req.same_side_helpful) {
        return kPercent;
    }
    if (req.resistance_pct <= 0) {
        return 0;
    }
    const ScalingConfig& cfg = ResolveConfig(req.config);
    const ScaleCurveProfile& profile = cfg.Curve(req.curve);
    const double res_factor = EvalPercentMult(std::clamp<core::i64>(req.resistance_pct, 0, kPercent));
    const double base = static_cast<double>(std::clamp<core::i64>(req.base_hit_pct, 0, kPercent)) * res_factor;
    const double int_sum = static_cast<double>(std::max<core::i64>(0, req.atk_int)) +
                           static_cast<double>(std::max<core::i64>(0, req.def_int)) +
                           static_cast<double>(kStatusIntAnchor);
    const double int_delta = static_cast<double>(kStatusIntDeltaScale) * profile.stat_leverage_mult *
                             static_cast<double>(req.atk_int - req.def_int) / int_sum;
    double bonus = 0.0;
    if (req.is_party_caster) {
        core::i64 rng_bonus = 0;
        if (req.lucky_rng) {
            rng_bonus = kStatusLuckyBonusPct;
        } else if (req.modern_rng) {
            rng_bonus = kStatusSmoothBonusPct;
        }
        bonus = static_cast<double>(profile.status_hit_bias_pct + rng_bonus);
    } else if (req.world_tier > kWorldTierNeutral) {
        bonus = static_cast<double>(std::clamp(req.world_tier, 0, cfg.dragon_tier.max_tier)) *
                cfg.dragon_tier.enemy_status_per_tier;
    }
    core::i64 pct = std::clamp<core::i64>(std::llround(base + int_delta + bonus), kStatusMinPct, kStatusMaxPct);
    if (req.is_party_caster && (req.modern_rng || req.lucky_rng)) {
        pct = std::clamp<core::i64>(EvalTrueHitAboveHalf(pct), kStatusMinPct, kStatusMaxPct);
    }
    return pct;
}

core::i64 EvalStatChangeDelta(const StatChangeScaleRequest& req) noexcept {
    if (req.delta == 0) {
        return 0;
    }
    const ScalingConfig& cfg = ResolveConfig(req.config);
    const ScaleCurveProfile& profile = cfg.Curve(req.curve);
    const double dt_buff_bonus = EvalWorldTierProfile(req.world_tier, 1, kMaxLevelClassic, &cfg).party_buff_bonus_pct;
    if (req.delta > 0) {
        if (!req.scaling_active || (!req.is_party_caster && req.tier == EnemyEncounterTier::ScriptedEvent)) {
            return std::min<core::i64>(req.delta, cfg.combat.buff_step_cap_pct);
        }
        const double bonus_pct = EvalHyperbolicCap(static_cast<double>(std::max<core::i64>(0, req.atk_int)),
                                                   profile.buff_max_bonus_pct + dt_buff_bonus, kBuffScaleIntHalfK);
        const core::i64 max_step = std::min<core::i64>(cfg.combat.buff_step_cap_pct, (req.delta * 3) / 2);
        return SafeScale(req.delta, 1.0 + (bonus_pct / static_cast<double>(kPercent)), req.delta,
                         std::max<core::i64>(req.delta, max_step));
    }
    const core::i64 cap_neg = req.is_boss_target ? cfg.combat.debuff_cap_boss : cfg.combat.debuff_cap_normal;
    if (!req.scaling_active) {
        return std::max<core::i64>(req.delta, cap_neg);
    }
    const double int_sum = static_cast<double>(std::max<core::i64>(0, req.atk_int)) +
                           static_cast<double>(std::max<core::i64>(0, req.def_int)) + kDebuffIntAnchor;
    const double ratio = static_cast<double>(req.atk_int - req.def_int) / int_sum;
    const double dt_debuff_mult =
        req.world_tier > kWorldTierNeutral
            ? (1.0 + (cfg.combat.dt_debuff_per_tier *
                      static_cast<double>(std::clamp(req.world_tier, 0, cfg.dragon_tier.max_tier))))
            : 1.0;
    const double factor = std::max(0.5, 1.0 + (profile.debuff_ratio_scale * ratio)) * dt_debuff_mult;
    const double boss_base = req.is_boss_target ? cfg.combat.boss_debuff_base_factor : 1.0;
    const core::i64 mag = SafeScale(-req.delta, boss_base * factor, 1, -cap_neg);
    return std::clamp<core::i64>(-mag, cap_neg, -1);
}

core::i64 EvalBoundedStatBonusDelta(core::i64 raw_stat, core::i64 soft_cap, double max_bonus_pct, double half_k,
                                    core::i32 setting_pct, ScaleCurve curve, const ScalingConfig* config) noexcept {
    if (setting_pct == 0 || max_bonus_pct <= 0.0 || half_k <= 0.0) {
        return 0;
    }
    const auto eff = static_cast<double>(EvalEffectiveStat(raw_stat, soft_cap, curve, config));
    return std::llround(EvalHyperbolicBonus(eff, max_bonus_pct, half_k, setting_pct));
}

core::i64 EvalBoundedStatBonusPct(core::i64 raw_stat, core::i64 soft_cap, double max_bonus_pct, double half_k,
                                  core::i32 setting_pct, bool is_party, ScaleCurve curve, core::i32 extra_edge_pct,
                                  core::i32 comeback_pct, const ScalingConfig* config) noexcept {
    if (setting_pct == 0 || max_bonus_pct <= 0.0 || half_k <= 0.0) {
        return kPercent;
    }
    const core::i64 delta =
        EvalBoundedStatBonusDelta(raw_stat, soft_cap, max_bonus_pct, half_k, setting_pct, curve, config);
    const core::i64 sym_pct = setting_pct > 0 ? (kPercent + delta) : std::max<core::i64>(kPercent - delta, 10);
    if (!is_party) {
        return sym_pct;
    }
    const core::i32 edge = ResolvePartyEdgePct(curve, setting_pct, extra_edge_pct, comeback_pct, config);
    return edge > 0 ? (sym_pct + edge) : sym_pct;
}

core::i64 ScalePowerLaw(core::i64 value, core::i64 target_level, core::i64 base_level, double exponent,
                        core::i64 floor_val, core::i64 ceiling, const ScalingConfig* config) noexcept {
    if (value <= 0 || target_level <= 0 || base_level <= 0) {
        return value;
    }
    const ScalingConfig& cfg = ResolveConfig(config);
    const double ratio = cfg.EffectiveGrowthLevel(static_cast<double>(target_level)) /
                         cfg.EffectiveGrowthLevel(static_cast<double>(base_level));
    const double factor = std::pow(ratio, exponent);
    if (!std::isfinite(factor)) {
        return factor > 0.0 ? ceiling : floor_val;
    }
    return SafeScale(value, factor, floor_val, ceiling);
}

core::i64 ScaleEnemyAbilityPower(core::i64 value, int base_level, int effective_level, int /*curve*/, int cap,
                                 bool is_boss, EnemyEncounterTier tier, int boss_scaling_mode,
                                 const ScalingConfig* config) noexcept {
    if (value <= 0 || base_level <= 0 || effective_level <= 0 || effective_level == base_level) {
        return value;
    }
    const double mult =
        EvalEnemyAbilityLevelMult(base_level, effective_level, is_boss, tier, boss_scaling_mode, config);
    const core::i64 ceiling = cap > 0 ? static_cast<core::i64>(cap) : kDamageCapUncapped;
    return SafeScale(value, mult, 1, ceiling);
}

core::i64 EvalOpposedFactorPct(core::i64 atk_stat, core::i64 def_stat, core::i32 scaling_pct, ScaleCurve curve,
                               const ScalingConfig* config) noexcept {
    if (scaling_pct == 0 || atk_stat <= 0 || def_stat <= 0) {
        return kPercent;
    }
    const ScalingConfig& cfg = ResolveConfig(config);
    const ScaleCurveProfile& profile = cfg.Curve(curve);
    const auto eff_atk = static_cast<double>(EvalEffectiveStat(atk_stat, kMagicIntSoftCap, curve, &cfg));
    const auto eff_def = static_cast<double>(EvalEffectiveStat(def_stat, kMagicIntSoftCap, curve, &cfg));
    return EvalOpposedRatio(eff_atk, eff_def, scaling_pct, profile.opposed_min_pct, profile.opposed_max_pct);
}

core::i64 EvalTriageUrgencyPct(core::i64 hp, core::i64 max_hp) noexcept {
    if (max_hp <= 0 || hp <= 0 || hp * 2 >= max_hp) {
        return kPercent;
    }
    const double deficit = 1.0 - ((2.0 * static_cast<double>(hp)) / static_cast<double>(max_hp));
    const core::i64 bonus = std::llround(static_cast<double>(kTriageMaxBonusPct) * deficit * deficit);
    return kPercent + std::clamp<core::i64>(bonus, 0, kTriageMaxBonusPct);
}

core::i64 ScaleEquipRegen(core::i64 value, core::i64 max_hp, core::i32 field_regen_pct, ScaleCurve curve,
                          int world_tier, const ScalingConfig* config) noexcept {
    if (value <= 0 || (field_regen_pct <= 0 && max_hp <= kClassicPoolRefHp && curve == ScaleCurve::Off &&
                       world_tier <= kWorldTierNeutral)) {
        return value;
    }
    const ScalingConfig& cfg = ResolveConfig(config);
    double factor =
        cfg.Curve(curve).regen_mult * EvalWorldTierProfile(world_tier, 1, kMaxLevelClassic, &cfg).party_heal_mult;
    if (max_hp > kEquipRegenRefHp) {
        factor *= std::sqrt(static_cast<double>(max_hp) / static_cast<double>(kEquipRegenRefHp));
    }
    if (field_regen_pct > 0) {
        factor *= 1.0 + EvalPercentMult(field_regen_pct);
    }
    return SafeScale(value, factor, 1, kEquipRegenMax);
}

core::u64 EvalTurnRegenRateBp(const TurnRegenRequest& req) noexcept {
    const ScalingConfig& cfg = ResolveConfig(req.config);
    const core::i64 eff_stat = EvalEffectiveStat(req.raw_stat, kTurnRegenStatSoftCap, req.curve, &cfg);
    core::u64 rate_bp = (req.is_hp ? kTurnRegenBaseBp : kTurnRegenApBaseBp) +
                        (static_cast<core::u64>(eff_stat) / kTurnRegenStatDivisor);
    if (!req.is_party) {
        if (req.is_hp && req.healing) {
            const double factor =
                req.is_boss ? cfg.combat.enemy_turn_regen_boss_factor : cfg.combat.enemy_turn_regen_normal_factor;
            rate_bp =
                static_cast<core::u64>(std::max<core::i64>(0, std::llround(static_cast<double>(rate_bp) * factor)));
        }
        return rate_bp;
    }
    const core::i64 edged = req.healing
                                ? ApplyPartyEdge(static_cast<core::i64>(rate_bp), true, req.battle_regen_percent)
                                : ApplyPartyDrainEdge(static_cast<core::i64>(rate_bp), true, req.battle_regen_percent);
    rate_bp = static_cast<core::u64>(std::max<core::i64>(edged, 0));
    if (req.healing) {
        const double rmult = cfg.Curve(req.curve).regen_mult *
                             EvalWorldTierProfile(req.world_tier, 1, kMaxLevelClassic, &cfg).party_heal_mult;
        if (rmult != 1.0) {
            rate_bp =
                static_cast<core::u64>(std::max<core::i64>(0, std::llround(static_cast<double>(rate_bp) * rmult)));
        }
        if (req.formation_mult_pct != kPercent && req.formation_mult_pct > 0) {
            rate_bp = static_cast<core::u64>(SafeScale(static_cast<core::i64>(rate_bp),
                                                       EvalPercentMult(req.formation_mult_pct), 1, kDamageCapUncapped));
        }
    }
    if (req.is_hp && req.is_regen_specialist) {
        const core::i64 specialist_factor = req.healing ? kSproutRegenPercent : kSproutDrainPercent;
        rate_bp = static_cast<core::u64>(ApplyPartyFactor(static_cast<core::i64>(rate_bp), specialist_factor));
    }
    return rate_bp;
}

core::i64 EvalTurnRegenPerRound(core::i64 max_val, const TurnRegenRequest& req) noexcept {
    if (max_val <= 0 || req.battle_regen_percent == 0) {
        return 0;
    }
    const core::u64 rate_bp = EvalTurnRegenRateBp(req);
    const auto mag = static_cast<double>(std::abs(req.battle_regen_percent));
    const double raw = (static_cast<double>(max_val) * static_cast<double>(rate_bp) * mag) /
                       (static_cast<double>(kFixedPointScale) * static_cast<double>(kPercent));
    if (!std::isfinite(raw) || raw <= 0.0) {
        return 0;
    }
    const core::i64 amount = std::min<core::i64>(std::llround(raw), static_cast<core::i64>(kDamageCapUncapped));
    return req.healing ? amount : -amount;
}

core::i64 ScaleEnemyStat(const EnemyStatScaleRequest& req) noexcept {
    return (req.at_sentinel || req.value <= 0) ? req.value
                                               : ScalingSystem::ResolveOnce(ScalingSystem::BuildEnemyStatPlan(req));
}

core::i64 ScaleAbilityDamage(const AbilityScaleRequest& req) noexcept {
    return req.value <= 0 ? req.value : ScalingSystem::ResolveOnce(ScalingSystem::BuildAbilityPlan(req));
}

core::i64 ScaleHealAmount(const HealScaleRequest& req) noexcept {
    return req.value == 0 ? 0 : ScalingSystem::ResolveOnce(ScalingSystem::BuildHealPlan(req));
}

core::i64 ScaleItemEffect(const ItemScaleRequest& req) noexcept {
    return req.value == 0 ? 0 : ScalingSystem::ResolveOnce(ScalingSystem::BuildItemPlan(req));
}

namespace {
[[nodiscard]] core::i32 CompressNonGuaranteedCritPct(double raw_chance, const ScalingConfig& cfg) noexcept {
    if (!std::isfinite(raw_chance) || raw_chance <= 0.0) {
        return 0;
    }
    const auto cap_i = std::clamp<core::i32>(cfg.combat.max_non_guaranteed_crit_pct, 15, 75);
    const auto cap = static_cast<double>(cap_i);
    const double knee =
        std::min(static_cast<double>(std::clamp<core::i32>(cfg.combat.crit_soft_knee_pct, 10, 60)), cap - 1.0);
    if (raw_chance <= knee) {
        return static_cast<core::i32>(std::clamp<core::i64>(std::llround(raw_chance), 1, cap_i));
    }
    const double excess = raw_chance - knee;
    const double span = cap - knee;
    const double compressed = knee + EvalHyperbolicCap(excess, span, span * 1.25);
    return static_cast<core::i32>(std::clamp<core::i64>(std::llround(compressed), 1, cap_i));
}
} // namespace

core::i32 EvalPhysicalCritChancePct(const PhysicalCritRequest& req) noexcept {
    if (req.raw_chance <= 0) {
        return 0;
    }
    if (req.raw_chance >= kPercent) {
        return kPercent;
    }
    const ScalingConfig& cfg = ResolveConfig(req.config);
    const ScaleCurveProfile& profile = cfg.Curve(req.curve);
    auto chance = static_cast<double>(req.raw_chance);
    if (req.crit_agi_scaling != 0) {
        const core::i64 delta = EvalBoundedStatBonusDelta(req.atk_agi, kCritAgiSoftCap, profile.crit_cap_pct,
                                                          kCritAgiHalfK, req.crit_agi_scaling, req.curve, &cfg);
        chance =
            req.crit_agi_scaling > 0 ? (chance + static_cast<double>(delta)) : (chance - static_cast<double>(delta));
        if (chance <= 0.0) {
            return 0;
        }
        if (req.is_party && req.crit_agi_scaling > 0) {
            constexpr core::i32 kCritPartyEdgeDivisor = 5;
            constexpr core::i32 kCritMaxPartyEdgePct = 2;
            chance += static_cast<double>(
                std::min(PartyEdgePercent(req.crit_agi_scaling) / kCritPartyEdgeDivisor, kCritMaxPartyEdgePct));
        }
        if (!req.is_reprisal && req.atk_agi > 0 && req.def_agi > 0) {
            constexpr core::i64 kCritOpposedDivisor = 5;
            constexpr core::i64 kCritOpposedMaxShift = 3;
            const core::i64 opposed_pct =
                EvalOpposedFactorPct(req.atk_agi, req.def_agi, req.crit_agi_scaling, req.curve, &cfg);
            chance += static_cast<double>(std::clamp<core::i64>((opposed_pct - kPercent) / kCritOpposedDivisor,
                                                                -kCritOpposedMaxShift, kCritOpposedMaxShift));
        }
    }
    if (req.is_party) {
        if (req.is_reprisal) {
            chance += static_cast<double>(profile.reprisal_bias_pct);
        }
        chance += static_cast<double>(req.rng_bonus_pct);
        if (req.world_tier > kWorldTierNeutral) {
            chance += static_cast<double>(
                EvalWorldTierProfile(req.world_tier, req.party_avg_level, req.max_level, &cfg).party_crit_bonus_pct);
        }
    } else if (req.world_tier > kWorldTierNeutral) {
        chance += static_cast<double>(cfg.EnemyCritDtBonus(req.world_tier));
    }
    return CompressNonGuaranteedCritPct(chance, cfg);
}

core::i32 EvalSpellCritChancePct(const SpellCritRequest& req) noexcept {
    if (req.base_pct <= 0) {
        return 0;
    }
    if (req.base_pct >= kPercent) {
        return kPercent;
    }
    const ScalingConfig& cfg = ResolveConfig(req.config);
    const ScaleCurveProfile& profile = cfg.Curve(req.curve);
    const core::i64 eff_int = EvalEffectiveStat(req.caster_int, kMagicIntSoftCap, req.curve, &cfg);
    constexpr double kSpellCritIntMaxBonusPct = 8.0;
    constexpr double kSpellCritIntHalfK = 220.0;
    const double int_bonus =
        EvalHyperbolicCap(static_cast<double>(eff_int), kSpellCritIntMaxBonusPct, kSpellCritIntHalfK);
    const core::i64 phys_share = std::max<core::i32>(0, req.caster_phys_crit) / kSpellCritPhysicalShareDivisor;
    constexpr core::i64 kSpellCritOpposedDivisor = 4;
    constexpr core::i64 kSpellCritOpposedMaxShift = 3;
    const core::i64 opposed_pct = EvalOpposedFactorPct(req.caster_int, req.target_int, kPercent, req.curve, &cfg);
    const core::i64 opposed_shift = std::clamp<core::i64>((opposed_pct - kPercent) / kSpellCritOpposedDivisor,
                                                          -kSpellCritOpposedMaxShift, kSpellCritOpposedMaxShift);
    double chance = static_cast<double>(req.base_pct) + int_bonus + static_cast<double>(phys_share + opposed_shift);
    if (req.is_party) {
        chance += static_cast<double>(profile.spell_crit_bonus_pct + req.rng_bonus_pct);
    } else if (req.rng_bonus_pct > 0) {
        chance += static_cast<double>(std::min<core::i32>(req.rng_bonus_pct, cfg.combat.enemy_spell_crit_dt_cap));
    }
    return CompressNonGuaranteedCritPct(chance, cfg);
}

core::i64 ScaleHazardDamage(const HazardScaleRequest& req) noexcept {
    if (req.value <= 0 || !req.enemy_scaling_active || req.max_hp <= kFloorDamageRefHp) {
        return req.value;
    }
    const double factor = std::sqrt(static_cast<double>(req.max_hp) / static_cast<double>(kFloorDamageRefHp));
    core::i64 scaled = SafeScale(req.value, factor, 1, kFloorDamageMax);
    if (req.is_party && req.edge_setting_pct != 0) {
        scaled =
            ScalingSystem::ClampResult(ApplyPartyDrainEdge(scaled, true, req.edge_setting_pct), 1, kFloorDamageMax);
    }
    return scaled;
}

core::i64 ScaleReward(const RewardScaleRequest& req) noexcept {
    if (req.value <= 0) {
        return req.value;
    }
    switch (req.kind) {
    case RewardKind::EnemyExp:
    case RewardKind::EnemyCurrency:
        return ScalingSystem::ResolveOnce(ScalingSystem::BuildRewardPlan(req));
    case RewardKind::ExpShare:
        return ScalePercentRound(req.value, req.factor, req.ceiling);
    case RewardKind::CurrencyPayout:
    case RewardKind::ItemCount:
    default:
        return MultiplyCapped(req.value, req.factor, req.ceiling);
    }
}

} // namespace sim::scaling
