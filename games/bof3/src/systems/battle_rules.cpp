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
constexpr f64 kModernEvasionFactor = 0.5;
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
    const f64 raw_pct =
        std::clamp(accuracy_pct - (defender.evasion * kModernEvasionFactor), kMinHitChancePct, kMaxHitChancePct);
    return rng.RollPercent(static_cast<i32>(std::llround(raw_pct)), is_ally_attacker);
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
