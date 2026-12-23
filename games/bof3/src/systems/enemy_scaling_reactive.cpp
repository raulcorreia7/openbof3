#include <bof3/systems/enemy_scaling.hpp>

#include <algorithm>
#include <cmath>
#include <limits>

namespace bof3::systems {

namespace {

constexpr i64 kPercentScale = 100;
constexpr f64 kTriageThresholdRatio = 0.50;
constexpr f64 kDifficultyPerLevelPct = 2.0;
constexpr f64 kDifficultyPerExtraPackPct = 5.0;
constexpr f64 kRegenDefenseRef = 100.0;
constexpr f64 kRegenDefenseBonusScale = 0.15;
constexpr i64 kMaxDifficultyLevelDelta = 200;

[[nodiscard]] i64 ScaleVitalProportional(i64 current, i64 old_max, i64 new_max) noexcept {
    if (current <= 0 || new_max <= 0) return 0;
    if (old_max <= 0) return new_max;
    const f64 ratio = static_cast<f64>(current) / static_cast<f64>(old_max);
    return std::clamp<i64>(ClampScaledResult(static_cast<f64>(new_max) * ratio, 0, new_max), 0, new_max);
}

[[nodiscard]] i64 ScaleAnchoredReward(i64 value, i64 target_lvl, i64 base_lvl, f64 exp,
                                      ScalingFormula formula) noexcept {
    if (value == 0 || base_lvl <= 0 || target_lvl <= 0 || target_lvl == base_lvl) return value;
    const f64 ratio = EvalAnchoredLevelRatio(target_lvl, base_lvl, formula);
    const f64 scaled = static_cast<f64>(value) * std::pow(ratio, exp);
    if (value > 0) return ClampScaledResult(scaled, kMinScaledStatValue, kUnboundedScaleCeiling);
    return ClampScaledResult(scaled, -kUnboundedScaleCeiling, -kMinScaledStatValue);
}

[[nodiscard]] EnemyEncounterTier ResolveEffectiveTier(EnemyEncounterTier explicit_tier, bool is_boss,
                                                      BossScalingMode mode) noexcept {
    const EnemyEncounterTier base_tier =
        (explicit_tier == EnemyEncounterTier::Normal && is_boss) ? EnemyEncounterTier::MajorBoss : explicit_tier;
    return ResolveEnemyEncounterTier(base_tier, mode);
}

} // namespace

i64 EvalOpposedFactorPct(i64 atk_stat, i64 def_stat, i32 scaling_pct, sim::ScaleCurve curve,
                         Opt<ScalingFormula> formula) noexcept {
    if (scaling_pct == 0 || atk_stat <= 0 || def_stat <= 0) return kPercentScale;
    const ScalingFormula active_formula = formula.has_value() ? *formula : ScalingFormulaFromCurve(curve);
    const ScalingFormulaProfile& profile = FormulaProfile(active_formula);
    const i64 eff_atk = ApplySoftCap(atk_stat, kUnboundStatCap, curve);
    const i64 eff_def = ApplySoftCap(def_stat, kUnboundStatCap, curve);
    const f64 ratio = (static_cast<f64>(eff_atk) + kOpposedAnchor) / (static_cast<f64>(eff_def) + kOpposedAnchor);
    const f64 weight = std::clamp(std::abs(static_cast<f64>(scaling_pct)) / static_cast<f64>(kPercentScale), 0.1, 1.0);
    const f64 pct = static_cast<f64>(kPercentScale) * std::pow(ratio, profile.opposed_exponent * weight);
    return std::clamp<i64>(ClampScaledResult(pct, profile.opposed_min_pct, profile.opposed_max_pct),
                           profile.opposed_min_pct, profile.opposed_max_pct);
}

i64 EvalTriageUrgencyPct(i64 target_hp, i64 target_max_hp) noexcept {
    if (target_max_hp <= 0 || target_hp <= 0) return kPercentScale;
    const f64 hp_ratio = static_cast<f64>(target_hp) / static_cast<f64>(target_max_hp);
    if (hp_ratio >= kTriageThresholdRatio) return kPercentScale;
    const f64 deficit = (kTriageThresholdRatio - hp_ratio) / kTriageThresholdRatio;
    const i64 bonus = ClampScaledResult(deficit * static_cast<f64>(kMaxTriageUrgencyPct), 0, kMaxTriageUrgencyPct);
    return kPercentScale + bonus;
}

i64 EvalEncounterDifficultyPct(i64 level_delta, u32 extra_pack_count) noexcept {
    if (level_delta <= 0 && extra_pack_count == 0u) return kPercentScale;
    const i64 safe_delta = std::clamp<i64>(level_delta, 0, kMaxDifficultyLevelDelta);
    const f64 bonus = (static_cast<f64>(safe_delta) * kDifficultyPerLevelPct) +
                      (static_cast<f64>(extra_pack_count) * kDifficultyPerExtraPackPct);
    return std::min<i64>(kMaxDifficultyRewardPct, kPercentScale + ClampScaledResult(bonus, 0, kMaxDifficultyRewardPct));
}

u32 ComputeEnemyPackDelta(EnemyPackScaling mode, i32 encounter_id, EnemyEncounterTier tier, i64 base_level,
                          i64 effective_level, i64 pack_delta_step, i32 dragon_trial) noexcept {
    if (mode == EnemyPackScaling::Off || encounter_id != encounter_ids::kRandom || tier != EnemyEncounterTier::Normal) {
        return 0u;
    }
    const i64 max_extra = MaxExtraPackForMode(mode);
    if (max_extra <= 0) return 0u;
    const i64 level_extra = (base_level > 0 && effective_level > base_level && pack_delta_step > 0)
                                ? ((effective_level - base_level) / pack_delta_step)
                                : 0;
    const i64 raw = level_extra + std::max<i32>(0, EvalDragonTrialProfile(dragon_trial).pack_delta);
    return static_cast<u32>(std::clamp<i64>(raw, 0, max_extra));
}

namespace {

[[nodiscard]] bool IsRegenScalingActive(const RegenScaleRequest& req) noexcept {
    return req.formula.has_value() || req.field_regen_pct != 0 || req.max_hp > kDefaultPoolRefMax ||
           req.defense_or_int > 0 || req.dragon_trial > kDragonTrialNeutral;
}

[[nodiscard]] f64 RegenCurveMultiplier(const RegenScaleRequest& req, f64 scaled) noexcept {
    if (scaled <= 0.0) return 1.0;
    const ScalingFormula active_formula = req.formula.value_or(ScalingFormula::Balanced);
    const f64 dt_mult =
        EvalDynamicDifficultyCoupling(req.dragon_trial, active_formula == ScalingFormula::Classic).regen_dt_mult;
    return FormulaProfile(active_formula).regen_mult * dt_mult;
}

} // namespace

i64 ScaleRegenStep(const RegenScaleRequest& req) noexcept {
    if (!req.enabled || req.value == 0 || !IsRegenScalingActive(req)) return req.value;
    f64 scaled = static_cast<f64>(req.value);
    if (req.max_hp > kDefaultRegenRefHp) {
        scaled *= std::sqrt(static_cast<f64>(req.max_hp) / static_cast<f64>(kDefaultRegenRefHp));
    }
    if (req.defense_or_int > 0 && scaled > 0.0) {
        scaled *= (1.0 + (static_cast<f64>(req.defense_or_int) / kRegenDefenseRef) * kRegenDefenseBonusScale);
    }
    if (req.field_regen_pct != 0) {
        scaled *= (1.0 + static_cast<f64>(req.field_regen_pct) / static_cast<f64>(kPercentScale));
    }
    scaled *= RegenCurveMultiplier(req, scaled);
    if (scaled > 0.0 && req.current_hp > 0 && req.max_hp > 0) {
        scaled *= static_cast<f64>(EvalTriageUrgencyPct(req.current_hp, req.max_hp)) / static_cast<f64>(kPercentScale);
    }
    if (req.favored_party && scaled < 0.0) {
        scaled *= static_cast<f64>(kPercentScale - kPartyHazardMitigationPct) / static_cast<f64>(kPercentScale);
    }
    return ClampScaledResult(scaled);
}

i64 ScaleHazardDamage(const HazardScaleRequest& req) noexcept {
    if (req.value <= 0 || !req.enemy_scaling_active || req.max_hp <= kDefaultHazardRefHp) return req.value;
    const f64 ratio = std::sqrt(static_cast<f64>(req.max_hp) / static_cast<f64>(kDefaultHazardRefHp));
    f64 raw = static_cast<f64>(req.value) * ratio;
    if (req.favored_party) {
        raw *= static_cast<f64>(kPercentScale - kPartyHazardMitigationPct) / static_cast<f64>(kPercentScale);
    }
    return ClampScaledResult(raw, kMinScaledStatValue, kUnboundedScaleCeiling);
}

namespace {

[[nodiscard]] i64 ScaleRewardCurrency(const RewardScaleRequest& req) noexcept {
    const ScalingFormula active_formula = req.formula.value_or(ScalingFormulaFromCurve(req.curve));
    const f64 exp = req.kind == RewardKind::Exp ? kEnemyExpExponent : kEnemyZennyExponent;
    const i64 base_out = ScaleAnchoredReward(req.value, req.effective_level, req.base_level, exp, active_formula);
    const i64 diff_pct = EvalEncounterDifficultyPct(req.effective_level - req.base_level, req.extra_pack_count);
    const DragonTrialProfile dt = EvalDragonTrialProfile(req.dragon_trial);
    const f64 dt_mul = req.kind == RewardKind::Exp ? dt.exp_mul : dt.zenny_mul;
    const bool is_scaled = req.effective_level != req.base_level || req.dragon_trial != kDragonTrialNeutral;
    const f64 reward_mult = is_scaled ? FormulaProfile(active_formula).enemy_reward_mult : 1.0;
    const f64 boss_bonus = ((req.is_boss || IsBossEncounterTier(req.tier)) && is_scaled) ? kBossRewardBonusFactor : 1.0;
    return ClampScaledResult(static_cast<f64>(base_out) *
                             (static_cast<f64>(diff_pct) / static_cast<f64>(kPercentScale)) * dt_mul * reward_mult *
                             boss_bonus);
}

[[nodiscard]] i64 ScaleRewardReinforcements(const RewardScaleRequest& req) noexcept {
    if (req.encounter_id != encounter_ids::kRandom || req.tier != EnemyEncounterTier::Normal) return 0;
    if (req.enemy_pack_scaling != EnemyPackScaling::Off) {
        return static_cast<i64>(ComputeEnemyPackDelta(req.enemy_pack_scaling, req.encounter_id, req.tier,
                                                      req.base_level, req.effective_level, req.pack_delta_step,
                                                      req.dragon_trial));
    }
    const i64 level_extra = (req.base_level > 0 && req.effective_level > req.base_level && req.pack_delta_step > 0)
                                ? ((req.effective_level - req.base_level) / req.pack_delta_step)
                                : 0;
    return level_extra + EvalDragonTrialProfile(req.dragon_trial).pack_delta;
}

} // namespace

i64 ScaleReward(const RewardScaleRequest& req) noexcept {
    if (!req.enabled || req.tier == EnemyEncounterTier::ScriptedEvent) return req.value;
    switch (req.kind) {
    case RewardKind::Exp:
    case RewardKind::Zenny:
        return ScaleRewardCurrency(req);
    case RewardKind::Reinforcements:
        return ScaleRewardReinforcements(req);
    case RewardKind::PackCount: {
        const i64 extra = ScaleReward({0, RewardKind::Reinforcements, req.base_level, req.effective_level,
                                       req.pack_delta_step, req.max_pack_size, 0u, req.curve, req.dragon_trial, false,
                                       true, req.tier, req.enemy_pack_scaling, req.encounter_id});
        const i64 total = std::max<i64>(0, req.value) + extra;
        return req.max_pack_size > kUnboundedPackSize ? std::min<i64>(total, static_cast<i64>(req.max_pack_size))
                                                      : total;
    }
    }
    return req.value;
}

i64 ScaleEconomyPrice(const EconomyScaleRequest& req) noexcept {
    if (req.value == 0 || req.rate_pct == kNeutralRatePct) return req.value;
    return ClampScaledResult(static_cast<f64>(req.value) *
                             (static_cast<f64>(req.rate_pct) / static_cast<f64>(kPercentScale)));
}

i64 ScaleAdventureRate(const AdventureScaleRequest& req) noexcept {
    if (req.value == 0) return 0;
    f64 factor =
        req.rate_pct == kNeutralRatePct ? 1.0 : (static_cast<f64>(req.rate_pct) / static_cast<f64>(kPercentScale));
    if (req.attacker_agi > 0 && req.defender_agi > 0) {
        factor *=
            static_cast<f64>(EvalOpposedFactorPct(req.attacker_agi, req.defender_agi, kNeutralRatePct, req.curve)) /
            static_cast<f64>(kPercentScale);
    }
    if (req.kind == AdventureRateKind::DropRate || req.kind == AdventureRateKind::StealRate) {
        const i64 bonus = EvalEncounterDifficultyPct(req.level_delta, req.extra_pack_count) +
                          EvalDragonTrialProfile(req.dragon_trial).rate_bonus_pct;
        factor *= static_cast<f64>(bonus) / static_cast<f64>(kPercentScale);
    }
    return ClampScaledResult(static_cast<f64>(req.value) * factor);
}

u32 ComputeUnboundedPackCount(u32 base_pack_count, i64 base_level, i64 effective_level,
                              const EnemyScalingConfig& config, i32 encounter_id, EnemyEncounterTier tier) noexcept {
    const u32 delta = ComputeEnemyPackDelta(config.enemy_pack_scaling, encounter_id, tier, base_level, effective_level,
                                            config.pack_delta_step, config.dragon_trial);
    const i64 total = static_cast<i64>(base_pack_count) + static_cast<i64>(delta);
    const i64 bounded = config.max_pack_size > kUnboundedPackSize
                            ? std::min<i64>(total, static_cast<i64>(config.max_pack_size))
                            : total;
    return static_cast<u32>(std::clamp<i64>(bounded, 0, std::numeric_limits<u32>::max()));
}

i64 ScaleEnemyAbilityValue(i64 value, EnemyAbilityKind kind, i64 base_level, i64 effective_level,
                           const EnemyScalingConfig& config, EnemyEncounterTier tier) noexcept {
    return ScaleAbilityDamage({value,
                               kind,
                               base_level,
                               effective_level,
                               {},
                               {},
                               StatKind::Intelligence,
                               StatKind::Intelligence,
                               0,
                               0,
                               0,
                               false,
                               false,
                               config.curve,
                               config.dragon_trial,
                               IsBossEncounterTier(tier),
                               config.enabled,
                               tier,
                               config.boss_scaling_mode,
                               config.formula,
                               config.overdrive_boost});
}

ScaledEnemyResult ScaleEnemyAttributes(const BaseAttributes& base, i64 target_level, u32 base_pack_count,
                                       const EnemyScalingConfig& config, EnemyEncounterTier tier,
                                       i32 encounter_id) noexcept {
    const EnemyEncounterTier resolved = ResolveEffectiveTier(tier, false, config.boss_scaling_mode);
    ScaledEnemyResult out{base.level, base.level, 0u, resolved, base};
    if (!config.enabled || resolved == EnemyEncounterTier::ScriptedEvent || base.level <= 0 || target_level <= 0 ||
        (target_level == base.level && config.dragon_trial == kDragonTrialNeutral)) {
        return out;
    }
    out.effective_level = target_level;
    const u32 total_pack =
        ComputeUnboundedPackCount(base_pack_count, base.level, target_level, config, encounter_id, resolved);
    out.reinforcement_count = total_pack > base_pack_count ? (total_pack - base_pack_count) : 0u;
    out.scaled_stats.level = target_level;
    const auto scale_stat = [&](i64 v, EnemyStatKind kind) noexcept {
        return ScaleEnemyStat({v, kind, base.level, target_level, config.curve, config.dragon_trial,
                               IsBossEncounterTier(resolved), true, resolved, config.boss_scaling_mode, config.formula,
                               config.overdrive_boost});
    };
    out.scaled_stats.max_hp = scale_stat(base.max_hp, EnemyStatKind::Hp);
    out.scaled_stats.max_ap = scale_stat(base.max_ap, EnemyStatKind::Ap);
    out.scaled_stats.power = scale_stat(base.power, EnemyStatKind::Power);
    out.scaled_stats.defense = scale_stat(base.defense, EnemyStatKind::Defense);
    out.scaled_stats.agility = scale_stat(base.agility, EnemyStatKind::Agility);
    out.scaled_stats.intelligence = scale_stat(base.intelligence, EnemyStatKind::Intelligence);
    out.scaled_stats.luck = scale_stat(base.luck, EnemyStatKind::Power);
    return out;
}

void ApplyUnboundedEnemyScaling(entt::registry& reg, entt::entity enemy, i64 target_level,
                                const EnemyScalingConfig& config, EnemyEncounterTier tier) {
    if (!config.enabled || enemy == entt::null || !reg.valid(enemy)) return;
    auto* base = reg.try_get<BaseAttributes>(enemy);
    if (base == nullptr) return;
    const i64 old_hp = base->max_hp;
    const i64 old_ap = base->max_ap;
    *base = ScaleEnemyAttributes(*base, target_level, 1u, config, tier).scaled_stats;
    if (auto* vitals = reg.try_get<Vitals>(enemy)) {
        vitals->hp = ScaleVitalProportional(vitals->hp, old_hp, base->max_hp);
        vitals->ap = ScaleVitalProportional(vitals->ap, old_ap, base->max_ap);
    }
    MarkStatsDirty(reg, enemy);
}

} // namespace bof3::systems
