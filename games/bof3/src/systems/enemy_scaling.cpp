#include <bof3/systems/enemy_scaling.hpp>

#include <algorithm>
#include <cmath>

namespace bof3::systems {

namespace {

constexpr i64 kPercentScale = 100;

[[nodiscard]] i64 ScaleRelativeSigned(i64 value, i64 target_lvl, i64 base_lvl, f64 exp,
                                      sim::ScaleCurve curve) noexcept {
    if (value == 0 || base_lvl <= 0 || target_lvl <= 0 || target_lvl == base_lvl) return value;
    const bool neg = value < 0;
    const i64 scaled = sim::ScaleRelativeLevel(neg ? -value : value, target_lvl, base_lvl, exp, curve,
                                               kMinScaledStatValue, kUnboundedScaleCeiling);
    return neg ? -scaled : scaled;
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

} // namespace

bool IsAbilityPowerDerived(EnemyAbilityKind kind) noexcept {
    return kind == EnemyAbilityKind::Physical || kind == EnemyAbilityKind::HybridPhysical ||
           kind == EnemyAbilityKind::Breath;
}

f64 EvalCurveFactor(i64 target_level, i64 base_level, sim::ScaleCurve curve) noexcept {
    if (target_level <= 0 || base_level <= 0) return 1.0;
    if (curve == sim::ScaleCurve::Classic) return static_cast<f64>(target_level) / static_cast<f64>(base_level);
    const sim::StageCurveSpec spec = sim::LevelCurveSpec(curve);
    const f64 base_eval = sim::EvalStageCurve(static_cast<f64>(base_level), spec);
    return base_eval > 0.0 ? (sim::EvalStageCurve(static_cast<f64>(target_level), spec) / base_eval) : 1.0;
}

i64 ApplySoftCap(i64 raw, i64 soft_cap, sim::ScaleCurve curve) noexcept {
    return sim::EvalEffectiveStat(raw, soft_cap, curve);
}

i64 ApplyPlayerEdgeAndComeback(i64 value, i64 effective_stat, i32 scaling_pct, i64 divisor, sim::ScaleCurve curve,
                               bool favored_party, bool lucky_bonus, i64 current_hp, i64 max_hp) noexcept {
    if (value == 0 || effective_stat <= 0 || scaling_pct == 0 || divisor <= 0) return value;
    const i32 extra_edge = lucky_bonus ? kLuckyExtraEdgePct : 0;
    const i32 comeback = sim::EvalComebackBonusPct(current_hp, max_hp, favored_party, curve);
    const i64 pct = sim::ScaleCombatPercent(effective_stat, kUnboundStatCap, divisor, scaling_pct, favored_party, curve,
                                            extra_edge, comeback);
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
    const i64 scaled = ScaleRelativeSigned(req.value, req.effective_level, req.base_level,
                                           EnemyStatExponent(req.kind, req.is_boss), req.curve);
    if (req.dragon_trial == kDragonTrialNeutral) return scaled;
    const DragonTrialProfile dt = EvalDragonTrialProfile(req.dragon_trial);
    f64 mul = DragonTrialStatMultiplier(dt, req.kind == EnemyStatKind::Hp, req.kind == EnemyStatKind::Ap,
                                        req.kind == EnemyStatKind::Agility);
    if (req.is_boss && req.dragon_trial > kDragonTrialNeutral && req.kind != EnemyStatKind::Ap &&
        req.kind != EnemyStatKind::Agility) {
        mul *= 1.0 + (kBossTrialBonusPerTier * static_cast<f64>(req.dragon_trial));
    }
    return ClampScaledResult(static_cast<f64>(scaled) * mul, kMinScaledStatValue, kUnboundedScaleCeiling);
}

i64 ScaleAbilityDamage(const AbilityScaleRequest& req) noexcept {
    if (!req.enabled || req.value == 0 || IsUntouchedAbilityKind(req.kind)) return req.value;
    if (req.kind == EnemyAbilityKind::Heal || req.kind == EnemyAbilityKind::Revive) {
        return ScaleHealAmount({req.value, req.base_level, req.effective_level, req.user_stats.intelligence,
                                req.current_hp, req.user_stats.max_hp, req.target, req.magic_int_scaling_pct,
                                req.favored_party, req.lucky_bonus, false, req.curve, req.dragon_trial, req.is_boss,
                                req.enabled});
    }
    const f64 ab_exp = req.is_boss ? kBossAbilityExponent : kEnemyAbilityExponent;
    i64 base_out = IsAbilityPowerDerived(req.kind)
                       ? req.value
                       : ScaleRelativeSigned(req.value, req.effective_level, req.base_level, ab_exp, req.curve);
    if (!IsAbilityPowerDerived(req.kind) && req.dragon_trial != kDragonTrialNeutral) {
        f64 mul = EvalDragonTrialProfile(req.dragon_trial).ability_mul;
        if (req.is_boss && req.dragon_trial > kDragonTrialNeutral) {
            mul *= 1.0 + (kBossTrialBonusPerTier * static_cast<f64>(req.dragon_trial));
        }
        base_out = ClampScaledResult(static_cast<f64>(base_out) * mul);
    }
    const OpposedPair pair = ResolveOpposedPair(req);
    const i64 scaled =
        ApplyPlayerEdgeAndComeback(base_out, pair.atk_stat, pair.scaling_pct, pair.divisor, req.curve,
                                   req.favored_party, req.lucky_bonus, req.current_hp, req.user_stats.max_hp);
    const i64 opposed_pct = req.target.valid
                                ? EvalOpposedFactorPct(pair.atk_stat, pair.def_stat, pair.scaling_pct, req.curve)
                                : kPercentScale;
    return ApplyPct(scaled, opposed_pct);
}

i64 ScaleHealAmount(const HealScaleRequest& req) noexcept {
    if (!req.enabled || req.value == 0 || req.already_scaled_in_heal_hook) return req.value;
    const f64 ab_exp = req.is_boss ? kBossAbilityExponent : kEnemyAbilityExponent;
    i64 base_out = ScaleRelativeSigned(req.value, req.effective_level, req.base_level, ab_exp, req.curve);
    if (req.dragon_trial != kDragonTrialNeutral) {
        f64 mul = EvalDragonTrialProfile(req.dragon_trial).ability_mul;
        if (req.is_boss && req.dragon_trial > kDragonTrialNeutral) {
            mul *= 1.0 + (kBossTrialBonusPerTier * static_cast<f64>(req.dragon_trial));
        }
        base_out = ClampScaledResult(static_cast<f64>(base_out) * mul);
    }
    const i64 scaled =
        ApplyPlayerEdgeAndComeback(base_out, req.user_int, req.healing_int_scaling_pct, kPercentScale, req.curve,
                                   req.favored_party, req.lucky_bonus, req.current_hp, req.max_hp);
    const i64 triage_pct = req.target.valid ? EvalTriageUrgencyPct(req.target.hp, req.target.max_hp) : kPercentScale;
    return ApplyPct(scaled, triage_pct);
}

i64 ScaleItemEffect(const ItemScaleRequest& req) noexcept {
    if (!req.enabled || req.amount == 0) return req.amount;
    if (req.kind == ItemEffectKind::Offensive) {
        const i64 lvl_scaled =
            ScaleRelativeSigned(req.amount, req.effective_level, req.base_level, kEnemyAbilityExponent, req.curve);
        const i64 scaled =
            ApplyPlayerEdgeAndComeback(lvl_scaled, req.user_int, req.scaling_pct, kPercentScale, req.curve,
                                       req.favored_party, req.lucky_bonus, 0, req.target_max_pool);
        const i64 opp = req.target.valid
                            ? EvalOpposedFactorPct(req.user_int, req.target.intelligence, req.scaling_pct, req.curve)
                            : kPercentScale;
        return ApplyPct(scaled, opp);
    }
    if (req.scaling_pct == 0 && req.target_max_pool <= req.retail_ref_max) return req.amount;
    const bool neg = req.amount < 0;
    f64 mag = static_cast<f64>(neg ? -req.amount : req.amount);
    if (req.retail_ref_max > 0 && req.target_max_pool > req.retail_ref_max) {
        mag *= std::sqrt(static_cast<f64>(req.target_max_pool) / static_cast<f64>(req.retail_ref_max));
    }
    const i64 rounded = ClampScaledResult(mag, kMinScaledStatValue, kUnboundedScaleCeiling);
    const auto gentle_pct = static_cast<i32>(std::llround(static_cast<f64>(req.scaling_pct) * kConsumableIntFactor));
    i64 out = ApplyPlayerEdgeAndComeback(rounded, req.user_int, gentle_pct, kPercentScale, req.curve, req.favored_party,
                                         req.lucky_bonus, 0, req.target_max_pool);
    if (req.target.valid) out = ApplyPct(out, EvalTriageUrgencyPct(req.target.hp, req.target.max_hp));
    return neg ? -out : out;
}

i32 EvalSpellCritChancePct(const SpellCritRequest& req) noexcept {
    if (req.base_pct <= 0) return 0;
    if (req.base_pct >= kNeutralRatePct) return kNeutralRatePct;
    const i64 eff_int = sim::EvalEffectiveStat(req.caster_int, kUnboundStatCap, req.curve);
    const i64 int_bonus = eff_int > 0 ? (eff_int / kSpellCritIntDivisor) : 0;
    const i64 phys_bonus = req.caster_phys_crit > 0 ? (req.caster_phys_crit / kSpellCritPhysShareDivisor) : 0;
    const i64 raw = static_cast<i64>(req.base_pct) + int_bonus + phys_bonus;
    const i64 opp = EvalOpposedFactorPct(req.caster_int, req.target_int, kNeutralRatePct, req.curve);
    i64 pct = ApplyPct(raw, opp);
    if (req.is_party) {
        pct = ApplyPct(pct, kNeutralRatePct + kSpellCritPartyEdgePct) + req.rng_bonus_pct;
    }
    return static_cast<i32>(std::clamp<i64>(pct, 1, kSpellCritMaxNonGuaranteedPct));
}

i64 ApplySpellCritDamage(i64 damage, i64 cap) noexcept {
    if (damage <= 0) return damage;
    const i64 boosted = ApplyPct(damage, kSpellCritDamagePct);
    return cap > 0 ? std::min(boosted, cap) : boosted;
}

} // namespace bof3::systems
