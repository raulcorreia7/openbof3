#include <bof3/systems/enemy_scaling.hpp>

#include <algorithm>
#include <cmath>

namespace bof3::systems {

namespace {

constexpr i64 kPercentScale = 100;
constexpr i64 kMinNegativeScalePct = 25;

[[nodiscard]] ScalingFormula ResolveFormula(Opt<ScalingFormula> explicit_formula, sim::ScaleCurve curve) noexcept {
    return explicit_formula.has_value() ? *explicit_formula : ScalingFormulaFromCurve(curve);
}

[[nodiscard]] EnemyEncounterTier ResolveRequestTier(EnemyEncounterTier tier, bool is_boss,
                                                    BossScalingMode mode) noexcept {
    const EnemyEncounterTier base_tier =
        (tier == EnemyEncounterTier::Normal && is_boss) ? EnemyEncounterTier::MajorBoss : tier;
    return ResolveEnemyEncounterTier(base_tier, mode);
}

[[nodiscard]] i64 ScaleAnchoredSigned(i64 value, i64 target_lvl, i64 base_lvl, f64 exp,
                                      ScalingFormula formula) noexcept {
    if (value == 0 || exp <= 0.0 || base_lvl <= 0 || target_lvl <= 0 || target_lvl == base_lvl) return value;
    const f64 ratio = EvalAnchoredLevelRatio(target_lvl, base_lvl, formula);
    const f64 scaled = static_cast<f64>(value) * std::pow(ratio, exp);
    if (value > 0) return ClampScaledResult(scaled, kMinScaledStatValue, kUnboundedScaleCeiling);
    return ClampScaledResult(scaled, -kUnboundedScaleCeiling, -kMinScaledStatValue);
}

[[nodiscard]] i64 StatComponentScaled(const ResolvedAttributes& stats, StatKind kind) noexcept {
    const i64 raw = static_cast<i64>(std::llround(stats.get(kind)));
    return kind == StatKind::MaxHp ? (raw / kDefaultHpHybridScaleDivisor) : raw;
}

[[nodiscard]] bool IsUntouchedAbilityKind(EnemyAbilityKind kind) noexcept {
    return kind == EnemyAbilityKind::PercentHp || kind == EnemyAbilityKind::InstantDeath ||
           kind == EnemyAbilityKind::Cleanse || kind == EnemyAbilityKind::Utility ||
           kind == EnemyAbilityKind::StatChange;
}

[[nodiscard]] i64 ApplyPct(i64 value, i64 pct) noexcept {
    if (value == 0 || pct == kPercentScale) return value;
    return ClampScaledResult(static_cast<f64>(value) * (static_cast<f64>(pct) / static_cast<f64>(kPercentScale)));
}

[[nodiscard]] f64 FormulaBossPressure(ScalingFormula formula, EnemyEncounterTier tier, BossScalingMode boss_mode,
                                      i32 dragon_trial, bool is_hp, bool overdrive_boost) noexcept {
    f64 mul = HeroicBoostActive(formula, overdrive_boost) ? kOverdrivePressureMul : 1.0;
    if (!IsBossEncounterTier(tier)) return mul;
    mul *= FormulaProfile(formula).boss_pressure_mul;
    if (boss_mode == BossScalingMode::TieredBosses && dragon_trial > kDragonTrialNeutral) {
        const f64 per_tier = is_hp ? kBossTrialHpBonusPerTier : kBossTrialCoreBonusPerTier;
        mul *= 1.0 + (per_tier * static_cast<f64>(dragon_trial));
    }
    return mul;
}

[[nodiscard]] i32 ClampLevelForTrial(i64 level) noexcept {
    return static_cast<i32>(std::max<i64>(1, level));
}

struct OpposedPair {
    i64 atk_stat = 0;
    i64 def_stat = 0;
    i32 scaling_pct = 0;
    i64 divisor = kPercentScale;
};

[[nodiscard]] OpposedPair ResolveBreathPair(const AbilityScaleRequest& req) noexcept {
    const i32 pct = req.skill_pwr_scaling_pct != 0 ? req.skill_pwr_scaling_pct : req.magic_int_scaling_pct;
    const i64 eff_hp = ApplySoftCap(req.user_stats.max_hp, kDefaultBreathHpSoftCap, req.curve);
    const i64 def_breath = req.target.valid ? ((req.target.max_hp / 2) + (req.target.level * 4)) : 0;
    return {eff_hp / kDefaultHpHybridScaleDivisor, def_breath, pct, kPercentScale};
}

[[nodiscard]] OpposedPair ResolveDrainHpPair(const AbilityScaleRequest& req) noexcept {
    const bool is_pwr = req.primary_stat == StatKind::Power;
    const i64 atk = is_pwr ? req.user_stats.power : req.user_stats.intelligence;
    const i32 pct = is_pwr ? req.skill_pwr_scaling_pct : req.magic_int_scaling_pct;
    return {atk, req.target.valid ? req.target.intelligence : 0, pct, kPercentScale};
}

[[nodiscard]] OpposedPair ResolveOpposedPair(const AbilityScaleRequest& req) noexcept {
    const CombatantSnapshot& t = req.target;
    const i64 phys_def = t.valid ? (t.defense + (t.agility / 4)) : 0;
    const i64 mag_def = t.valid ? t.intelligence : 0;
    switch (req.kind) {
    case EnemyAbilityKind::Physical:
        return {req.user_stats.power + (req.user_stats.agility / 2), phys_def, req.skill_pwr_scaling_pct,
                kPercentScale};
    case EnemyAbilityKind::HybridPhysical:
        return {EvalCompositeStat(req.user_stats, req.primary_stat, req.secondary_stat), phys_def,
                req.skill_pwr_scaling_pct, kPercentScale};
    case EnemyAbilityKind::Breath:
        return ResolveBreathPair(req);
    case EnemyAbilityKind::DrainHp:
        return ResolveDrainHpPair(req);
    case EnemyAbilityKind::DrainAp:
        return {req.user_stats.intelligence, mag_def, req.magic_int_scaling_pct,
                kPercentScale * kDefaultApDrainIntDivisor};
    case EnemyAbilityKind::Magic:
    case EnemyAbilityKind::Dragon:
        return {req.user_stats.intelligence, mag_def, req.magic_int_scaling_pct, kPercentScale};
    default:
        return {};
    }
}

[[nodiscard]] i32 CapPctForAbility(const ScalingFormulaProfile& profile, EnemyAbilityKind kind) noexcept {
    return IsAbilityPowerDerived(kind) ? profile.skill_cap_pct : profile.magic_cap_pct;
}

[[nodiscard]] i64 EvalAbilityBaseValue(const AbilityScaleRequest& req, EnemyEncounterTier tier,
                                       ScalingFormula formula) noexcept {
    if (IsAbilityPowerDerived(req.kind) || req.favored_party) return req.value;
    // Zero spell triple-dipping: scale enemy base value once by tier ability exponent.
    i64 base_out =
        ScaleAnchoredSigned(req.value, req.effective_level, req.base_level, ExponentsForTier(tier).ability, formula);
    if (!IsAbilityPowerDerived(req.kind) && !req.favored_party &&
        (req.dragon_trial != kDragonTrialNeutral || IsBossEncounterTier(tier) ||
         HeroicBoostActive(formula, req.overdrive_boost))) {
        const i32 eff_lvl = ResolvePartyAvgLevelForWorldTier(req.effective_level, req.party_avg_level);
        const i32 max_lvl = std::max(req.max_level, eff_lvl);
        const f64 mul =
            EvalDragonTrialProfile(req.dragon_trial, eff_lvl, max_lvl).ability_mul *
            FormulaBossPressure(formula, tier, req.boss_scaling_mode, req.dragon_trial, false, req.overdrive_boost);
        base_out = ClampScaledResult(static_cast<f64>(base_out) * mul);
    }
    return base_out;
}

[[nodiscard]] i64 ApplyPartyAbilityBonus(i64 base_out, const AbilityScaleRequest& req, const OpposedPair& pair,
                                         const ScalingFormulaProfile& profile) noexcept {
    if (!req.favored_party) return base_out;
    const bool heroic = HeroicBoostActive(profile.formula, req.overdrive_boost);
    const i64 bonus = EvalBoundedPlayerBonusPct(pair.atk_stat, std::abs(pair.scaling_pct),
                                                CapPctForAbility(profile, req.kind), heroic);
    const i32 edge =
        profile.party_edge_pct + (heroic ? kOverdriveEdgeBonusPct : 0) + (req.lucky_bonus ? kLuckyExtraEdgePct : 0);
    return ApplyPct(base_out, kPercentScale + bonus + edge);
}

[[nodiscard]] f64 EnemyCurveStatMul(ScalingFormula formula, bool is_def, bool level_or_trial) noexcept {
    if (!level_or_trial) return 1.0;
    const f64 mult = FormulaProfile(formula).enemy_stat_mult;
    return is_def ? (1.0 + (kEnemyDefMultDamping * (mult - 1.0))) : mult;
}

[[nodiscard]] i64 ScalePercentHpAbility(const AbilityScaleRequest& req, ScalingFormula formula) noexcept {
    const bool heroic = HeroicBoostActive(formula, req.overdrive_boost);
    if (!req.favored_party || (formula == ScalingFormula::Classic && !heroic)) return req.value;
    const i32 bonus_pct = FormulaProfile(formula).percent_hp_bonus_pct + (heroic ? kOverdrivePercentHpBonusPct : 0);
    return ApplyPct(req.value, kPercentScale + bonus_pct);
}

[[nodiscard]] i64 ScaleOffensiveItemEffect(const ItemScaleRequest& req, ScalingFormula formula,
                                           f64 source_mult) noexcept {
    const bool is_weapon_eff = req.source == ItemUseSource::WeaponEffect;
    const i64 eff_stat = is_weapon_eff ? std::max(req.user_int, req.user_pwr / 2) : req.user_int;
    const i64 lvl_scaled =
        ScaleAnchoredSigned(req.amount, req.effective_level, req.base_level, kEnemyAbilityExponent, formula);
    const i64 scaled =
        ApplyPlayerEdgeAndComeback(lvl_scaled, eff_stat, req.scaling_pct, kPercentScale, req.curve, req.favored_party,
                                   req.lucky_bonus, 0, req.target_max_pool, formula, req.overdrive_boost);
    const i64 opp = req.target.valid
                        ? EvalOpposedFactorPct(eff_stat, req.target.intelligence, req.scaling_pct, req.curve, formula)
                        : kPercentScale;
    return ClampScaledResult(static_cast<f64>(ApplyPct(scaled, opp)) * source_mult);
}

[[nodiscard]] i64 ScaleEnemyStatMultiplier(i64 scaled, const EnemyStatScaleRequest& req, EnemyEncounterTier tier,
                                           ScalingFormula formula) noexcept {
    const bool is_hp = req.kind == EnemyStatKind::Hp;
    const bool is_ap = req.kind == EnemyStatKind::Ap;
    const bool is_def = req.kind == EnemyStatKind::Defense;
    const bool is_agi = req.kind == EnemyStatKind::Agility;
    const bool level_or_trial = req.effective_level != req.base_level || req.dragon_trial != kDragonTrialNeutral;
    const bool gets_pressure = !is_ap && !is_def && !is_agi;
    const bool heroic = HeroicBoostActive(formula, req.overdrive_boost);
    if (!level_or_trial && (!IsBossEncounterTier(tier) || !gets_pressure) && (!heroic || !gets_pressure)) {
        return scaled;
    }
    const i32 eff_lvl = ResolvePartyAvgLevelForWorldTier(req.effective_level, req.party_avg_level);
    const i32 max_lvl = std::max(req.max_level, eff_lvl);
    const DragonTrialProfile dt = EvalDragonTrialProfile(req.dragon_trial, eff_lvl, max_lvl);
    f64 mul = DragonTrialStatMultiplier(dt, is_hp, is_ap, is_agi, is_def) *
              EnemyCurveStatMul(formula, is_def, level_or_trial);
    if (gets_pressure) {
        mul *= FormulaBossPressure(formula, tier, req.boss_scaling_mode, req.dragon_trial, is_hp, req.overdrive_boost);
    }
    return ClampScaledResult(static_cast<f64>(scaled) * mul, kMinScaledStatValue, kUnboundedScaleCeiling);
}

[[nodiscard]] i64 ApplyHealPartyScaling(i64 base_out, const HealScaleRequest& req, const ScalingFormulaProfile& profile,
                                        ScalingFormula formula) noexcept {
    if (!req.favored_party) return base_out;
    i64 scaled = base_out;
    if (req.user_int > 0 && req.healing_int_scaling_pct != 0) {
        const bool heroic = HeroicBoostActive(formula, req.overdrive_boost);
        const i64 bonus = EvalBoundedPlayerBonusPct(req.user_int, std::abs(req.healing_int_scaling_pct),
                                                    profile.heal_cap_pct, heroic);
        scaled = ApplyPct(base_out, kPercentScale + bonus + profile.party_edge_pct);
    }
    if (req.dragon_trial > kDragonTrialNeutral) {
        const f64 dt_heal =
            EvalDynamicDifficultyCoupling(req.dragon_trial, formula == ScalingFormula::Classic).heal_item_mult;
        scaled = ClampScaledResult(static_cast<f64>(scaled) * dt_heal);
    }
    return scaled;
}

} // namespace

bool IsAbilityPowerDerived(EnemyAbilityKind kind) noexcept {
    return kind == EnemyAbilityKind::Physical || kind == EnemyAbilityKind::HybridPhysical ||
           kind == EnemyAbilityKind::Breath;
}

i64 ScalePlayerLevelUpGain(i64 gain, ScalingFormula formula, bool overdrive_boost, i32 dragon_trial) noexcept {
    if (gain <= 0) return gain;
    const bool heroic = HeroicBoostActive(formula, overdrive_boost);
    if (formula == ScalingFormula::Classic && !heroic && dragon_trial <= kDragonTrialNeutral) return gain;
    const DynamicDifficultyCoupling dt =
        EvalDynamicDifficultyCoupling(dragon_trial, formula == ScalingFormula::Classic);
    const i32 pct =
        FormulaProfile(formula).player_growth_pct + (heroic ? kOverdriveGrowthBonusPct : 0) + dt.growth_bonus_pct;
    const i64 scaled = ApplyPct(gain, static_cast<i64>(pct));
    return std::max(gain, scaled);
}

f64 EvalEffectiveGrowthLevel(f64 lvl) noexcept {
    if (lvl <= kGrowthEarlyKnee) return lvl + kEnemyLevelAnchor;
    if (lvl <= kGrowthClassicCap) return kGrowthEarlyEnd + (kGrowthMidSlope * (lvl - kGrowthEarlyKnee));
    return kGrowthMidEnd + (kGrowthLateSlope * (lvl - kGrowthClassicCap));
}

f64 EvalAnchoredLevelRatio(i64 target_level, i64 base_level, ScalingFormula formula) noexcept {
    (void)formula;
    if (target_level <= 0 || base_level <= 0 || target_level == base_level) return 1.0;
    const f64 num = EvalEffectiveGrowthLevel(static_cast<f64>(target_level));
    const f64 den = EvalEffectiveGrowthLevel(static_cast<f64>(base_level));
    if (num <= 0.0 || den <= 0.0) return 1.0;
    return num / den;
}

f64 EvalCurveFactor(i64 target_level, i64 base_level, sim::ScaleCurve curve) noexcept {
    return EvalAnchoredLevelRatio(target_level, base_level, ScalingFormulaFromCurve(curve));
}

i64 EvalBoundedPlayerBonusPct(i64 effective_stat, i32 scaling_pct, i32 max_cap_pct, bool overdrive_boost) noexcept {
    if (effective_stat <= 0 || scaling_pct <= 0 || max_cap_pct <= 0) return 0;
    const f64 strength = std::clamp(static_cast<f64>(scaling_pct) / static_cast<f64>(kPercentScale), 0.0, 2.0);
    const f64 cap = static_cast<f64>(max_cap_pct) + (overdrive_boost ? kOverdriveBoostBonusPct : 0.0);
    const f64 bonus = EvalHyperbolicCap(static_cast<f64>(effective_stat) * strength, cap, kPlayerStatHalfK);
    return ClampScaledResult(bonus, 0, static_cast<i64>(std::llround(cap)));
}

i64 ApplySoftCap(i64 raw, i64 soft_cap, sim::ScaleCurve curve) noexcept {
    return sim::EvalEffectiveStat(raw, soft_cap, curve);
}

i64 ApplyPlayerEdgeAndComeback(i64 value, i64 effective_stat, i32 scaling_pct, i64 divisor, sim::ScaleCurve curve,
                               bool favored_party, bool lucky_bonus, i64 current_hp, i64 max_hp,
                               Opt<ScalingFormula> formula, bool overdrive_boost) noexcept {
    if (value == 0 || divisor <= 0) return value;
    const ScalingFormula active_formula = ResolveFormula(formula, curve);
    const ScalingFormulaProfile& profile = FormulaProfile(active_formula);
    i64 pct = kPercentScale;
    if (effective_stat > 0 && scaling_pct != 0) {
        const i64 bonus =
            EvalBoundedPlayerBonusPct(effective_stat, std::abs(scaling_pct), profile.magic_cap_pct, overdrive_boost);
        pct = scaling_pct > 0 ? (kPercentScale + bonus) : std::max<i64>(kMinNegativeScalePct, kPercentScale - bonus);
    }
    if (favored_party) {
        const bool heroic = HeroicBoostActive(active_formula, overdrive_boost);
        const i32 edge =
            profile.party_edge_pct + (heroic ? kOverdriveEdgeBonusPct : 0) + (lucky_bonus ? kLuckyExtraEdgePct : 0);
        const i32 comeback = (max_hp > 0 && current_hp > 0 && current_hp * 2 < max_hp)
                                 ? static_cast<i32>(std::llround(
                                       static_cast<f64>(profile.comeback_max_pct) *
                                       (1.0 - (2.0 * static_cast<f64>(current_hp) / static_cast<f64>(max_hp)))))
                                 : 0;
        pct += static_cast<i64>(edge + comeback);
    }
    return ApplyPct(value, pct);
}

i64 EvalCompositeStat(const ResolvedAttributes& stats, StatKind primary, StatKind secondary) noexcept {
    const i64 a = StatComponentScaled(stats, primary);
    return secondary == primary ? a : (a + (StatComponentScaled(stats, secondary) / 2));
}

i64 ClampScaledResult(f64 value, i64 floor_val, i64 ceil_val) noexcept {
    if (!std::isfinite(value)) return value > 0.0 ? ceil_val : floor_val;
    if (value >= static_cast<f64>(ceil_val)) return ceil_val;
    if (value <= static_cast<f64>(floor_val)) return floor_val;
    return std::clamp<i64>(static_cast<i64>(std::llround(value)), floor_val, ceil_val);
}

i64 ScaleEnemyStat(const EnemyStatScaleRequest& req) noexcept {
    if (!req.enabled || req.value <= 0 || IsSentinelVital(req.value)) return req.value;
    const EnemyEncounterTier tier = ResolveRequestTier(req.tier, req.is_boss, req.boss_scaling_mode);
    if (tier == EnemyEncounterTier::ScriptedEvent) return req.value;
    const ScalingFormula formula = ResolveFormula(req.formula, req.curve);
    const f64 exp = EnemyTierStatExponent(req.kind, tier);
    const i64 scaled = ScaleAnchoredSigned(req.value, req.effective_level, req.base_level, exp, formula);
    return ScaleEnemyStatMultiplier(scaled, req, tier, formula);
}

i64 ScaleAbilityDamage(const AbilityScaleRequest& req) noexcept {
    if (!req.enabled || req.value == 0) return req.value;
    const ScalingFormula formula = ResolveFormula(req.formula, req.curve);
    if (req.kind == EnemyAbilityKind::PercentHp) return ScalePercentHpAbility(req, formula);
    if (IsUntouchedAbilityKind(req.kind)) return req.value;
    const EnemyEncounterTier tier = ResolveRequestTier(req.tier, req.is_boss, req.boss_scaling_mode);
    if (req.kind == EnemyAbilityKind::Heal || req.kind == EnemyAbilityKind::Revive) {
        return ScaleHealAmount({req.value, req.base_level, req.effective_level, req.user_stats.intelligence,
                                req.current_hp, req.user_stats.max_hp, req.target, req.magic_int_scaling_pct,
                                req.favored_party, req.lucky_bonus, false, req.curve, req.dragon_trial, req.is_boss,
                                req.enabled, req.tier, req.boss_scaling_mode, req.formula, req.overdrive_boost});
    }
    if (tier == EnemyEncounterTier::ScriptedEvent && !req.favored_party) return req.value;
    const i64 base_out = EvalAbilityBaseValue(req, tier, formula);
    const OpposedPair pair = ResolveOpposedPair(req);
    const i64 scaled = ApplyPartyAbilityBonus(base_out, req, pair, FormulaProfile(formula));
    i64 opposed_pct = req.target.valid
                          ? EvalOpposedFactorPct(pair.atk_stat, pair.def_stat, pair.scaling_pct, req.curve, formula)
                          : kPercentScale;
    if (!req.favored_party) {
        const bool is_phys = req.kind == EnemyAbilityKind::Physical || req.kind == EnemyAbilityKind::HybridPhysical;
        opposed_pct = std::min<i64>(opposed_pct, is_phys ? kPercentScale : kEnemyMagicOpposedMaxPct);
    }
    return ApplyPct(scaled, opposed_pct);
}

i64 ScaleHealAmount(const HealScaleRequest& req) noexcept {
    if (!req.enabled || req.value == 0 || req.already_scaled_in_heal_hook) return req.value;
    const EnemyEncounterTier tier = ResolveRequestTier(req.tier, req.is_boss, req.boss_scaling_mode);
    if (tier == EnemyEncounterTier::ScriptedEvent && !req.favored_party) return req.value;
    const ScalingFormula formula = ResolveFormula(req.formula, req.curve);
    const ScalingFormulaProfile& profile = FormulaProfile(formula);
    i64 base_out = req.favored_party ? req.value
                                     : ScaleAnchoredSigned(req.value, req.effective_level, req.base_level,
                                                           ExponentsForTier(tier).ability, formula);
    if (!req.favored_party && (req.dragon_trial != kDragonTrialNeutral || IsBossEncounterTier(tier) ||
                               HeroicBoostActive(formula, req.overdrive_boost))) {
        const i32 eff_lvl = ResolvePartyAvgLevelForWorldTier(req.effective_level, req.party_avg_level);
        const i32 max_lvl = std::max(ClampLevelForTrial(req.max_level), eff_lvl);
        const f64 mul =
            EvalDragonTrialProfile(req.dragon_trial, eff_lvl, max_lvl).ability_mul *
            FormulaBossPressure(formula, tier, req.boss_scaling_mode, req.dragon_trial, false, req.overdrive_boost);
        base_out = ClampScaledResult(static_cast<f64>(base_out) * mul);
    }
    const i64 scaled = ApplyHealPartyScaling(base_out, req, profile, formula);
    const i64 triage_pct = req.target.valid ? EvalTriageUrgencyPct(req.target.hp, req.target.max_hp) : kPercentScale;
    return ApplyPct(scaled, triage_pct);
}

i64 ScaleItemEffect(const ItemScaleRequest& req) noexcept {
    if (!req.enabled || req.amount == 0) return req.amount;
    const ScalingFormula formula = ResolveFormula(req.formula, req.curve);
    const ScalingFormulaProfile& profile = FormulaProfile(formula);
    const f64 source_mult =
        req.source == ItemUseSource::WeaponEffect ? profile.weapon_effect_mult : profile.item_effect_mult;
    if (req.kind == ItemEffectKind::Offensive) return ScaleOffensiveItemEffect(req, formula, source_mult);
    const bool active = req.scaling_pct != 0 || req.target_max_pool > req.retail_ref_max || req.formula.has_value() ||
                        req.dragon_trial > kDragonTrialNeutral;
    if (!active) return req.amount;
    const bool neg = req.amount < 0;
    f64 mag = static_cast<f64>(neg ? -req.amount : req.amount);
    if (req.retail_ref_max > 0 && req.target_max_pool > req.retail_ref_max) {
        mag *= std::sqrt(static_cast<f64>(req.target_max_pool) / static_cast<f64>(req.retail_ref_max));
    }
    const i64 rounded = ClampScaledResult(mag, kMinScaledStatValue, kUnboundedScaleCeiling);
    const auto gentle_pct = static_cast<i32>(std::llround(static_cast<f64>(req.scaling_pct) * kConsumableIntFactor));
    i64 out = ApplyPlayerEdgeAndComeback(rounded, req.user_int, gentle_pct, kPercentScale, req.curve, req.favored_party,
                                         req.lucky_bonus, 0, req.target_max_pool, formula, req.overdrive_boost);
    const f64 dt_mult =
        EvalDynamicDifficultyCoupling(req.dragon_trial, formula == ScalingFormula::Classic).heal_item_mult;
    out = ClampScaledResult(static_cast<f64>(out) * source_mult * dt_mult, kMinScaledStatValue, kUnboundedScaleCeiling);
    if (req.target.valid) out = ApplyPct(out, EvalTriageUrgencyPct(req.target.hp, req.target.max_hp));
    return neg ? -out : out;
}

i32 EvalSpellCritChancePct(const SpellCritRequest& req) noexcept {
    if (req.base_pct <= 0) return 0;
    if (req.base_pct >= kNeutralRatePct) return kNeutralRatePct;
    const ScalingFormula formula = ResolveFormula(req.formula, req.curve);
    const ScalingFormulaProfile& profile = FormulaProfile(formula);
    const i64 eff_int = sim::EvalEffectiveStat(req.caster_int, kUnboundStatCap, req.curve);
    const i64 int_bonus = eff_int > 0 ? (eff_int / kSpellCritIntDivisor) : 0;
    const i64 phys_bonus = req.caster_phys_crit > 0 ? (req.caster_phys_crit / kSpellCritPhysShareDivisor) : 0;
    const i64 raw = static_cast<i64>(req.base_pct) + int_bonus + phys_bonus;
    const i64 opp = EvalOpposedFactorPct(req.caster_int, req.target_int, kNeutralRatePct, req.curve, formula);
    i64 pct = ApplyPct(raw, opp);
    if (req.is_party) {
        const i32 bonus =
            profile.spell_crit_bonus_pct + (req.overdrive_boost ? kOverdriveSpellCritBonusPct : 0) + req.rng_bonus_pct;
        pct = ApplyPct(pct, kNeutralRatePct + kSpellCritPartyEdgePct) + bonus;
    }
    return static_cast<i32>(std::clamp<i64>(pct, 1, kSpellCritMaxNonGuaranteedPct));
}

i64 ApplySpellCritDamage(i64 damage, i64 cap) noexcept {
    if (damage <= 0) return damage;
    const i64 boosted = ApplyPct(damage, kSpellCritDamagePct);
    return cap > 0 ? std::min(boosted, cap) : boosted;
}

} // namespace bof3::systems
