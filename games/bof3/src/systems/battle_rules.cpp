#include <bof3/systems/battle.hpp>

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

[[nodiscard]] i64 round_clamped_i64(f64 value, i64 min_val) noexcept {
    return std::max(min_val, static_cast<i64>(std::llround(value)));
}

[[nodiscard]] f64 offensive_stat(const ResolvedAttributes& attacker, const SpellPrototype* spell) noexcept {
    if (spell == nullptr) return static_cast<f64>(attacker.power);
    return spell->uses_intelligence ? static_cast<f64>(attacker.intelligence) : static_cast<f64>(attacker.power);
}

} // namespace

i64 VanillaRules::compute_damage(const ResolvedAttributes& attacker, const ResolvedAttributes& defender,
                                 const SpellPrototype* spell, bool is_ally_attacker, const Vitals& attacker_vitals,
                                 sim::DeterministicRng& rng) const {
    (void)is_ally_attacker;
    (void)attacker_vitals;
    (void)rng;
    const f64 offense = offensive_stat(attacker, spell);
    const f64 raw = spell != nullptr ? (spell->base_power + (offense * spell->power_scale)) : offense;
    const f64 delta = (spell != nullptr && spell->is_heal)
                          ? raw
                          : (raw - (static_cast<f64>(defender.defense) * kVanillaDefenseFactor));
    const i64 result = round_clamped_i64(delta, kMinCombatDelta);
    return damage_cap_ > kUnboundDamageCap ? std::min(result, damage_cap_) : result;
}

bool VanillaRules::check_hit(f64 accuracy_pct, const ResolvedAttributes& defender, bool is_ally_attacker,
                             sim::DeterministicRng& rng) const {
    (void)is_ally_attacker;
    const f64 chance = std::clamp(accuracy_pct - defender.evasion, kMinHitChancePct, kMaxHitChancePct);
    const auto roll = static_cast<f64>(rng.range(kPercentRollMin, kPercentRollMax));
    return roll <= chance;
}

bool VanillaRules::check_escape(const ResolvedAttributes& runner, i64 avg_enemy_agility, u32 attempts,
                                sim::DeterministicRng& rng, sim::PityAccumulator& pity) const {
    (void)attempts;
    (void)pity;
    const i64 diff = runner.agility - avg_enemy_agility;
    const i64 threshold =
        std::clamp<i64>(kVanillaEscapeBaseThreshold + diff, kVanillaEscapeMinThreshold, kVanillaEscapeMaxThreshold);
    const auto roll = static_cast<i64>(rng.range(kVanillaEscapeRollMin, kVanillaEscapeRollMax));
    return roll < threshold;
}

bool VanillaRules::check_examine_learn(i32 base_denom, u32 attempts, sim::DeterministicRng& rng,
                                       sim::PityAccumulator& pity) const {
    (void)attempts;
    (void)pity;
    if (base_denom <= 0) return false;
    return rng.range(kZeroRoll, static_cast<u64>(base_denom - 1)) == kZeroRoll;
}

i64 ModernRules::compute_damage(const ResolvedAttributes& attacker, const ResolvedAttributes& defender,
                                const SpellPrototype* spell, bool is_ally_attacker, const Vitals& attacker_vitals,
                                sim::DeterministicRng& rng) const {
    (void)rng;
    const auto raw_offense = static_cast<i64>(std::llround(offensive_stat(attacker, spell)));
    const i64 eff_offense = sim::eval_effective_stat(raw_offense, kUnboundStatCap, curve_);
    const f64 scaled_raw = spell != nullptr ? (spell->base_power + (static_cast<f64>(eff_offense) * spell->power_scale))
                                            : static_cast<f64>(eff_offense);

    f64 after_mitigation = scaled_raw;
    if (spell == nullptr || !spell->is_heal) {
        const f64 mit = sim::eval_rational_mitigation(static_cast<f64>(defender.defense), kModernMitigationScale);
        after_mitigation = scaled_raw * (kUnitFactor - mit);
    }

    const i32 comeback = sim::eval_comeback_bonus_pct(attacker_vitals.hp, attacker.max_hp, is_ally_attacker, curve_);
    const i64 base_pct =
        sim::apply_advantage_edge(kModernBaseAdvantagePct, is_ally_attacker, favored_edge_pct_, comeback);
    const f64 final_value = after_mitigation * (static_cast<f64>(base_pct) * kModernPercentToFactor);
    return round_clamped_i64(final_value, kMinCombatDelta);
}

bool ModernRules::check_hit(f64 accuracy_pct, const ResolvedAttributes& defender, bool is_ally_attacker,
                            sim::DeterministicRng& rng) const {
    const f64 raw_pct =
        std::clamp(accuracy_pct - (defender.evasion * kModernEvasionFactor), kMinHitChancePct, kMaxHitChancePct);
    return rng.roll_percent(static_cast<i32>(std::llround(raw_pct)), is_ally_attacker);
}

bool ModernRules::check_escape(const ResolvedAttributes& runner, i64 avg_enemy_agility, u32 attempts,
                               sim::DeterministicRng& rng, sim::PityAccumulator& pity) const {
    const i64 base =
        std::clamp<i64>(kModernEscapeBasePct + ((runner.agility - avg_enemy_agility) * kModernEscapeAgilityStepPct),
                        kModernEscapeMinPct, kModernEscapeMaxPct);
    pity.base_chance = static_cast<i32>(base);
    pity.ceiling = kModernPityCeilingPct;
    pity.step = kModernEscapePityStepPct;
    pity.max_misses = kModernEscapeMaxMisses;
    pity.consecutive_misses = attempts;
    return rng.roll_with_pity(pity, true);
}

bool ModernRules::check_examine_learn(i32 base_denom, u32 attempts, sim::DeterministicRng& rng,
                                      sim::PityAccumulator& pity) const {
    if (base_denom <= 0) return false;
    const i32 base_pct = std::max(kModernLearnMinBasePct, kModernPityCeilingPct / base_denom);
    pity.base_chance = base_pct;
    pity.ceiling = kModernPityCeilingPct;
    pity.step = kModernLearnPityStepPct;
    pity.max_misses = kModernLearnMaxMisses;
    pity.consecutive_misses = attempts;
    return rng.roll_with_pity(pity, true);
}

BattleContext::BattleContext() : rules(std::make_unique<ModernRules>()) {}

void BattleContext::set_rules(std::unique_ptr<IBattleRules> next_rules) noexcept {
    if (next_rules != nullptr) {
        rules = std::move(next_rules);
    }
}

} // namespace bof3::systems
