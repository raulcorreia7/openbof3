#include <bof3/systems/battle.hpp>
#include <bof3/systems/enemy_scaling.hpp>

#include <algorithm>
#include <cmath>

namespace bof3::systems {

namespace {

constexpr f64 kVanillaDefenseFactor = 0.5;
constexpr i64 kMinCombatDelta = 1;
constexpr f64 kMinHitChancePct = 5.0;
constexpr f64 kMaxHitChancePct = 100.0;
constexpr u64 kPercentRollMin = 1u;
constexpr u64 kPercentRollMax = 100u;
constexpr i64 kVanillaEscapeBaseThreshold = 44;
constexpr i64 kVanillaEscapeMinThreshold = 28;
constexpr i64 kVanillaEscapeMaxThreshold = 64;
constexpr u64 kVanillaEscapeRollMin = 0u;
constexpr u64 kVanillaEscapeRollMax = 63u;
constexpr f64 kModernMitigationScale = 120.0;
constexpr i64 kModernBaseAdvantagePct = 100;
constexpr f64 kModernPercentToFactor = 0.01;
constexpr i64 kMinPercent = 0;
constexpr i64 kMaxPercent = 100;
constexpr i64 kTrueHitThresholdPct = 50;
constexpr i64 kHitMinRawAccuracy = 1;
constexpr i64 kHitAgiDenomOffset = 30;
constexpr f64 kHitAgiWeight = 16.0;
constexpr f64 kEvadeAgiWeight = 22.0;
constexpr i64 kHitLevelDivisor = 4;
constexpr i64 kHitLevelDeltaMax = 5;
constexpr i64 kHitMaxDefEvasionPen = 18;
constexpr i64 kHitModernBonus = 2;
constexpr i64 kHitLuckyBonus = 4;
constexpr i64 kHitMinPct = 25;
constexpr i64 kEvadeModernBonus = 2;
constexpr i64 kEvadeLuckyBonus = 4;
constexpr i64 kEvadeOverdriveBonus = 3;
constexpr i64 kEvadeMaxPct = 65;
constexpr f64 kBuffIntHalfK = 180.0;
constexpr f64 kBuffOverdriveBonusPct = 10.0;
constexpr f64 kDebuffIntAnchor = 60.0;
constexpr f64 kDebuffMinFactor = 0.5;
constexpr i64 kModernEscapeBasePct = 40;
constexpr i64 kModernEscapeAgilityStepPct = 2;
constexpr i64 kModernEscapeMinPct = 20;
constexpr i64 kModernEscapeMaxPct = 90;
constexpr i32 kModernPityCeilingPct = 100;
constexpr i32 kModernEscapePityStepPct = 20;
constexpr u32 kModernEscapeMaxMisses = 3u;
constexpr i32 kModernLearnMinBasePct = 15;
constexpr i32 kModernLearnPityStepPct = 25;
constexpr u32 kModernLearnMaxMisses = 4u;
constexpr f64 kUnitFactor = 1.0;
constexpr u64 kZeroRoll = 0u;

[[nodiscard]] i64 RoundClampedI64(f64 value, i64 min_val) noexcept {
    return std::max(min_val, static_cast<i64>(std::llround(value)));
}

[[nodiscard]] f64 OffensiveStat(const ResolvedAttributes& attacker, const SpellPrototype* spell) noexcept {
    if (spell == nullptr) return static_cast<f64>(attacker.power);
    return spell->uses_intelligence ? static_cast<f64>(attacker.intelligence) : static_cast<f64>(attacker.power);
}

} // namespace

i64 EvalTrueHitAboveHalf(i64 pct) noexcept {
    if (pct > kTrueHitThresholdPct) return sim::EvalTrueHit2rn(pct);
    return std::clamp<i64>(pct, kMinPercent, kMaxPercent);
}

i64 EvalPhysicalHitChancePct(const HitChanceRequest& req) noexcept {
    const ScalingFormulaProfile& profile = FormulaProfile(req.formula);
    const i64 base = std::clamp<i64>(req.raw_accuracy, kHitMinRawAccuracy, kMaxPercent);
    const i64 agi_sum = req.atk_agi + req.def_agi + kHitAgiDenomOffset;
    const i64 agi_delta =
        agi_sum > 0
            ? static_cast<i64>(std::llround(kHitAgiWeight * profile.stat_leverage_mult *
                                            static_cast<f64>(req.atk_agi - req.def_agi) / static_cast<f64>(agi_sum)))
            : 0;
    const i64 lvl_delta =
        (req.atk_level > 0 && req.def_level > 0)
            ? std::clamp<i64>((req.atk_level - req.def_level) / kHitLevelDivisor, -kHitLevelDeltaMax, kHitLevelDeltaMax)
            : 0;
    const i64 def_eva_pen = std::min<i64>(kHitMaxDefEvasionPen, std::max<i64>(kMinPercent, req.def_evasion) / 2);
    i64 rng_bonus = 0;
    if (req.is_party_attacker) {
        if (req.rng_mode == sim::RngMode::Lucky) {
            rng_bonus = kHitLuckyBonus;
        } else if (req.rng_mode == sim::RngMode::Modern) {
            rng_bonus = kHitModernBonus;
        }
        rng_bonus += profile.hit_evade_bias_pct;
    }
    const i64 raw = std::clamp<i64>(base + agi_delta + lvl_delta - def_eva_pen + rng_bonus, kHitMinPct, kMaxPercent);
    if (req.is_party_attacker && (req.rng_mode == sim::RngMode::Modern || req.rng_mode == sim::RngMode::Lucky)) {
        return EvalTrueHitAboveHalf(raw);
    }
    return raw;
}

i64 EvalPhysicalEvadeChancePct(const EvadeChanceRequest& req) noexcept {
    const ScalingFormulaProfile& profile = FormulaProfile(req.formula);
    const i64 base = std::clamp<i64>(req.raw_evasion, kMinPercent, kMaxPercent);
    const i64 agi_sum = req.def_agi + req.atk_agi + kHitAgiDenomOffset;
    const i64 agi_delta =
        agi_sum > 0
            ? static_cast<i64>(std::llround(kEvadeAgiWeight * profile.stat_leverage_mult *
                                            static_cast<f64>(req.def_agi - req.atk_agi) / static_cast<f64>(agi_sum)))
            : 0;
    const i64 acc_gap =
        (req.atk_accuracy > 0 && req.atk_accuracy < kMaxPercent) ? ((kMaxPercent - req.atk_accuracy) / 2) : 0;
    i64 rng_bonus = 0;
    if (req.is_party_defender) {
        if (req.rng_mode == sim::RngMode::Lucky) {
            rng_bonus = kEvadeLuckyBonus;
        } else if (req.rng_mode == sim::RngMode::Modern) {
            rng_bonus = kEvadeModernBonus;
        }
        rng_bonus += profile.hit_evade_bias_pct;
    }
    const i64 od_bonus =
        (req.is_party_defender && HeroicBoostActive(req.formula, req.overdrive_scaling)) ? kEvadeOverdriveBonus : 0;
    const i64 floor_eva = base > 0 ? std::max<i64>(1, base / 2) : 0;
    return std::clamp<i64>(base + agi_delta + acc_gap + rng_bonus + od_bonus, floor_eva, kEvadeMaxPct);
}

i64 EvalReviveHitChancePct(const ReviveHitRequest& req) noexcept {
    if (req.is_party_target &&
        (req.rng_mode == sim::RngMode::Modern || req.rng_mode == sim::RngMode::Lucky || req.scaling_active)) {
        return kMaxPercent;
    }
    return std::clamp<i64>(req.raw_hit_pct, kMinPercent, kMaxPercent);
}

i64 EvalStatusAbilityHitChancePct(const StatusHitRequest& req) noexcept {
    if (req.same_side_helpful) return kMaxPercent;
    if (req.resistance_pct <= 0) return kMinPercent;
    const ScalingFormulaProfile& profile = FormulaProfile(req.formula);
    const i64 base = std::clamp<i64>(req.raw_hit_pct, kMinPercent, kMaxPercent);
    const i64 resisted = std::clamp<i64>(
        (base * std::clamp<i64>(req.resistance_pct, kMinPercent, kMaxPercent)) / kMaxPercent, kMinPercent, kMaxPercent);
    const i64 int_sum = req.atk_int + req.def_int + kStatusIntAnchor;
    const i64 int_delta =
        int_sum > 0
            ? static_cast<i64>(std::llround(kStatusIntDeltaScale * profile.stat_leverage_mult *
                                            static_cast<f64>(req.atk_int - req.def_int) / static_cast<f64>(int_sum)))
            : 0;
    i64 rng_bonus = 0;
    if (req.is_party_caster) {
        if (req.rng_mode == sim::RngMode::Lucky) {
            rng_bonus = kStatusLuckyBonusPct;
        } else if (req.rng_mode == sim::RngMode::Modern) {
            rng_bonus = kStatusModernBonusPct;
        }
        rng_bonus += profile.status_hit_bias_pct;
    }
    const i64 raw = std::clamp<i64>(resisted + int_delta + rng_bonus, kStatusMinPct, kStatusMaxPct);
    if (req.is_party_caster && (req.rng_mode == sim::RngMode::Modern || req.rng_mode == sim::RngMode::Lucky)) {
        return EvalTrueHitAboveHalf(raw);
    }
    return raw;
}

i64 EvalStatChangeDelta(const StatChangeScaleRequest& req) noexcept {
    if (req.delta == 0) return 0;
    const ScalingFormulaProfile& profile = FormulaProfile(req.formula);
    if (req.delta > 0) {
        const f64 eff_int = static_cast<f64>(std::max<i64>(0, req.atk_int));
        const f64 dt_bonus =
            EvalDynamicDifficultyCoupling(req.dragon_trial, req.formula == ScalingFormula::Classic).buff_dt_bonus_pct;
        const f64 max_bonus =
            profile.buff_max_bonus_pct +
            ((req.is_party_caster && HeroicBoostActive(req.formula, req.overdrive_boost)) ? kBuffOverdriveBonusPct
                                                                                          : 0.0) +
            dt_bonus;
        const f64 bonus_pct = EvalHyperbolicCap(eff_int, max_bonus, kBuffIntHalfK);
        const i64 scaled = static_cast<i64>(
            std::llround(static_cast<f64>(req.delta) * (1.0 + (bonus_pct / static_cast<f64>(kMaxPercent)))));
        const i64 max_step = std::min<i64>(kStatBuffMaxDelta, (req.delta * 3) / 2);
        return std::clamp<i64>(scaled, req.delta, max_step);
    }
    const f64 atk = static_cast<f64>(std::max<i64>(0, req.atk_int));
    const f64 def = static_cast<f64>(std::max<i64>(0, req.def_int));
    const f64 denom = atk + def + kDebuffIntAnchor;
    f64 factor =
        denom > 0.0 ? std::max(kDebuffMinFactor, 1.0 + (profile.debuff_ratio_scale * (atk - def) / denom)) : 1.0;
    if (req.target_is_boss) factor *= kBossDebuffBaseFactor;
    const i64 max_mag = req.target_is_boss ? kStatDebuffBossMaxMag : kStatDebuffNormalMaxMag;
    const i64 mag = std::clamp<i64>(static_cast<i64>(std::llround(static_cast<f64>(-req.delta) * factor)), 1, max_mag);
    return -mag;
}

i64 VanillaRules::ComputeDamage(const ResolvedAttributes& attacker, const ResolvedAttributes& defender,
                                const SpellPrototype* spell, bool is_ally_attacker, const Vitals& attacker_vitals,
                                sim::DeterministicRng& rng) const {
    (void)is_ally_attacker;
    (void)attacker_vitals;
    (void)rng;
    const f64 offense = OffensiveStat(attacker, spell);
    const f64 raw = spell != nullptr ? (spell->base_power + (offense * spell->power_scale)) : offense;
    const f64 delta = (spell != nullptr && spell->is_heal)
                          ? raw
                          : (raw - (static_cast<f64>(defender.defense) * kVanillaDefenseFactor));
    const i64 result = RoundClampedI64(delta, kMinCombatDelta);
    return m_damage_cap > kUnboundDamageCap ? std::min(result, m_damage_cap) : result;
}

bool VanillaRules::CheckHit(f64 accuracy_pct, const ResolvedAttributes& defender, bool is_ally_attacker,
                            sim::DeterministicRng& rng) const {
    (void)is_ally_attacker;
    const f64 chance = std::clamp(accuracy_pct - defender.evasion, kMinHitChancePct, kMaxHitChancePct);
    const auto roll = static_cast<f64>(rng.Range(kPercentRollMin, kPercentRollMax));
    return roll <= chance;
}

bool VanillaRules::CheckEscape(const ResolvedAttributes& runner, i64 avg_enemy_agility, u32 attempts,
                               sim::DeterministicRng& rng, sim::PityAccumulator& pity) const {
    (void)attempts;
    (void)pity;
    const i64 diff = runner.agility - avg_enemy_agility;
    const i64 threshold =
        std::clamp<i64>(kVanillaEscapeBaseThreshold + diff, kVanillaEscapeMinThreshold, kVanillaEscapeMaxThreshold);
    const auto roll = static_cast<i64>(rng.Range(kVanillaEscapeRollMin, kVanillaEscapeRollMax));
    return roll < threshold;
}

bool VanillaRules::CheckExamineLearn(i32 base_denom, u32 attempts, sim::DeterministicRng& rng,
                                     sim::PityAccumulator& pity) const {
    (void)attempts;
    (void)pity;
    if (base_denom <= 0) return false;
    return rng.Range(kZeroRoll, static_cast<u64>(base_denom - 1)) == kZeroRoll;
}

i64 ModernRules::ComputeDamage(const ResolvedAttributes& attacker, const ResolvedAttributes& defender,
                               const SpellPrototype* spell, bool is_ally_attacker, const Vitals& attacker_vitals,
                               sim::DeterministicRng& rng) const {
    m_last_crit = false;
    const auto raw_offense = static_cast<i64>(std::llround(OffensiveStat(attacker, spell)));
    const i64 eff_offense = sim::EvalEffectiveStat(raw_offense, kUnboundStatCap, m_curve);
    const f64 scaled_raw = spell != nullptr ? (spell->base_power + (static_cast<f64>(eff_offense) * spell->power_scale))
                                            : static_cast<f64>(eff_offense);

    f64 after_mitigation = scaled_raw;
    if (spell == nullptr || !spell->is_heal) {
        const f64 mit = sim::EvalRationalMitigation(static_cast<f64>(defender.defense), kModernMitigationScale);
        after_mitigation = scaled_raw * (kUnitFactor - mit);
    }

    const i32 comeback = sim::EvalComebackBonusPct(attacker_vitals.hp, attacker.max_hp, is_ally_attacker, m_curve);
    const i64 base_pct =
        sim::ApplyAdvantageEdge(kModernBaseAdvantagePct, is_ally_attacker, m_favored_edge_pct, comeback);
    const f64 final_value = after_mitigation * (static_cast<f64>(base_pct) * kModernPercentToFactor);
    i64 dmg = RoundClampedI64(final_value, kMinCombatDelta);
    if (spell != nullptr && !spell->is_heal && m_spell_crit_pct > 0) {
        i32 bonus = 0;
        if (rng.Mode() == sim::RngMode::Modern) {
            bonus = kSpellCritModernBonusPct;
        } else if (rng.Mode() == sim::RngMode::Lucky) {
            bonus = kSpellCritLuckyBonusPct;
        }
        const i32 chance =
            EvalSpellCritChancePct({.base_pct = m_spell_crit_pct,
                                    .caster_int = attacker.intelligence,
                                    .target_int = defender.intelligence,
                                    .caster_phys_crit = static_cast<i32>(std::llround(attacker.crit_rate)),
                                    .is_party = is_ally_attacker,
                                    .curve = m_curve,
                                    .rng_bonus_pct = bonus});
        if (chance >= kNeutralRatePct || rng.RollPercent(chance, is_ally_attacker)) {
            dmg = ApplySpellCritDamage(dmg);
            m_last_crit = true;
        }
    }
    return dmg;
}

bool ModernRules::CheckHit(f64 accuracy_pct, const ResolvedAttributes& defender, bool is_ally_attacker,
                           sim::DeterministicRng& rng) const {
    ResolvedAttributes neutral_attacker{};
    neutral_attacker.agility = defender.agility;
    neutral_attacker.level = defender.level;
    return CheckHitWithAttacker(accuracy_pct, neutral_attacker, defender, is_ally_attacker, rng, false);
}

bool ModernRules::CheckHitWithAttacker(f64 accuracy_pct, const ResolvedAttributes& attacker,
                                       const ResolvedAttributes& defender, bool is_ally_attacker,
                                       sim::DeterministicRng& rng, bool overdrive_boost) const {
    const i64 raw_acc = static_cast<i64>(std::llround(accuracy_pct));
    const i64 def_eva = static_cast<i64>(std::llround(defender.evasion));
    const i64 hit_pct = EvalPhysicalHitChancePct({
        .raw_accuracy = raw_acc,
        .atk_agi = attacker.agility,
        .def_agi = defender.agility,
        .atk_level = attacker.level,
        .def_level = defender.level,
        .def_evasion = def_eva,
        .is_party_attacker = is_ally_attacker,
        .rng_mode = rng.Mode(),
    });
    const auto hit_roll = static_cast<i64>(rng.Range(kPercentRollMin, kPercentRollMax));
    if (hit_roll > hit_pct) return false;
    const i64 evade_pct = EvalPhysicalEvadeChancePct({
        .raw_evasion = def_eva,
        .atk_agi = attacker.agility,
        .def_agi = defender.agility,
        .atk_accuracy = raw_acc,
        .is_party_defender = !is_ally_attacker,
        .rng_mode = rng.Mode(),
        .overdrive_scaling = overdrive_boost,
    });
    if (evade_pct <= 0) return true;
    const auto evade_roll = static_cast<i64>(rng.Range(kPercentRollMin, kPercentRollMax));
    return evade_roll > evade_pct;
}

bool ModernRules::CheckEscape(const ResolvedAttributes& runner, i64 avg_enemy_agility, u32 attempts,
                              sim::DeterministicRng& rng, sim::PityAccumulator& pity) const {
    const i64 base =
        std::clamp<i64>(kModernEscapeBasePct + ((runner.agility - avg_enemy_agility) * kModernEscapeAgilityStepPct),
                        kModernEscapeMinPct, kModernEscapeMaxPct);
    pity.base_chance = static_cast<i32>(base);
    pity.ceiling = kModernPityCeilingPct;
    pity.step = kModernEscapePityStepPct;
    pity.max_misses = kModernEscapeMaxMisses;
    pity.consecutive_misses = attempts;
    return rng.RollWithPity(pity, true);
}

bool ModernRules::CheckExamineLearn(i32 base_denom, u32 attempts, sim::DeterministicRng& rng,
                                    sim::PityAccumulator& pity) const {
    if (base_denom <= 0) return false;
    const i32 base_pct = std::max(kModernLearnMinBasePct, kModernPityCeilingPct / base_denom);
    pity.base_chance = base_pct;
    pity.ceiling = kModernPityCeilingPct;
    pity.step = kModernLearnPityStepPct;
    pity.max_misses = kModernLearnMaxMisses;
    pity.consecutive_misses = attempts;
    return rng.RollWithPity(pity, true);
}

BattleContext::BattleContext() : rules(std::make_unique<ModernRules>()) {}

void BattleContext::SetRules(std::unique_ptr<IBattleRules> next_rules) noexcept {
    if (next_rules != nullptr) {
        rules = std::move(next_rules);
    }
}

} // namespace bof3::systems
