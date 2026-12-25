#pragma once

// Signed Dragon Trial scaling profile:
//   tier < 0   : Whelp V..I (-5..-1, relaxed play)
//   tier == 0  : Standard (0, exact 1.0x identity at any party level)
//   tier 1..12 : Brood I..XII (+1..+12, escalating challenge)
//   tier 13..16: Kaiser XIII..XVI (+13..+16 default UI; unbounded compound scaling)

#include <engine/core/scalars.hpp>

#include <algorithm>
#include <cmath>

namespace bof3::systems {

using core::f64;
using core::i32;
using core::i64;

inline constexpr i32 kDragonTrialMinPreset = -5;
inline constexpr i32 kDragonTrialNeutral = 0;
inline constexpr i32 kDragonTrialBroodMax = 12;
inline constexpr i32 kDragonTrialMaxPreset = 16;

inline constexpr f64 kMagicWardHalfK = 250.0;
inline constexpr f64 kBossTrialHpBonusPerTier = 0.012;
inline constexpr f64 kBossTrialCoreBonusPerTier = 0.006;
inline constexpr f64 kOverdrivePressureMul = 1.03;
inline constexpr f64 kBossRewardBonusFactor = 1.25;
inline constexpr f64 kBroodHpBase = 1.10;
inline constexpr f64 kBroodApBase = 1.06;
inline constexpr f64 kBroodCoreBase = 1.032;
inline constexpr f64 kBroodDefBase = 1.016;
inline constexpr f64 kBroodAgiBase = 1.015;
inline constexpr f64 kBroodAbilityBase = 1.035;
inline constexpr f64 kBroodExpBase = 1.14;
inline constexpr f64 kBroodZennyBase = 1.12;
inline constexpr i32 kBroodRateBonusPerTierPct = 8;
inline constexpr i32 kBroodPackStepTiers = 4;

inline constexpr f64 kWhelpHpBase = 0.86;
inline constexpr f64 kWhelpCoreBase = 0.92;
inline constexpr f64 kWhelpAgiBase = 0.95;
inline constexpr f64 kWhelpRewardBase = 0.94;
inline constexpr f64 kWhelpRewardFloor = 0.70;

inline constexpr i32 kTrialClassicCapLevel = 99;
inline constexpr f64 kTrialPost99LogScale = 0.08;
inline constexpr f64 kTrialPost99LevelStep = 50.0;

// Hyperbolic diminishing returns: max_cap * (raw / (raw + half_k)).
[[nodiscard]] constexpr f64 EvalHyperbolicCap(f64 raw, f64 max_cap, f64 half_k = kMagicWardHalfK) noexcept {
    if (raw <= 0.0 || max_cap <= 0.0 || half_k <= 0.0) return 0.0;
    return max_cap * (raw / (raw + half_k));
}

struct DragonTrialProfile {
    i32 tier = kDragonTrialNeutral;
    f64 hp_mul = 1.0;
    f64 ap_mul = 1.0;
    f64 core_stat_mul = 1.0;
    f64 def_mul = 1.0;
    f64 agi_mul = 1.0;
    f64 ability_mul = 1.0;
    f64 exp_mul = 1.0;
    f64 zenny_mul = 1.0;
    f64 progression_mul = 1.0;
    i32 rate_bonus_pct = 0;
    i32 pack_delta = 0;
};

// Logarithmic post-99 progression escalation for positive Dragon Trial tiers.
[[nodiscard]] inline f64 EvalDragonTrialProgression(i32 tier, i32 party_avg_level = 1,
                                                    i32 max_level = kTrialClassicCapLevel) noexcept {
    if (tier <= kDragonTrialNeutral || party_avg_level <= kTrialClassicCapLevel || max_level <= kTrialClassicCapLevel) {
        return 1.0;
    }
    const f64 over = static_cast<f64>(party_avg_level - kTrialClassicCapLevel) / kTrialPost99LevelStep;
    const f64 tier_weight =
        static_cast<f64>(std::min(tier, kDragonTrialMaxPreset)) / static_cast<f64>(kDragonTrialMaxPreset);
    return 1.0 + (kTrialPost99LogScale * std::log(1.0 + over) * tier_weight);
}

// Computes a DragonTrialProfile with zero clamps on positive Brood/Kaiser tiers.
[[nodiscard]] inline DragonTrialProfile EvalDragonTrialProfile(i32 tier, i32 party_avg_level = 1,
                                                               i32 max_level = kTrialClassicCapLevel) noexcept {
    DragonTrialProfile out{};
    out.tier = tier;
    if (tier == kDragonTrialNeutral) return out;

    if (tier > kDragonTrialNeutral) {
        const auto t = static_cast<f64>(tier);
        const f64 pressure = EvalDragonTrialProgression(tier, party_avg_level, max_level);
        const f64 sqrt_pressure = std::sqrt(pressure);
        out.progression_mul = pressure;
        out.hp_mul = std::pow(kBroodHpBase, t) * pressure;
        out.ap_mul = std::pow(kBroodApBase, t) * sqrt_pressure;
        out.core_stat_mul = std::pow(kBroodCoreBase, t) * sqrt_pressure;
        out.def_mul = std::pow(kBroodDefBase, t);
        out.agi_mul = std::pow(kBroodAgiBase, t);
        out.ability_mul = std::pow(kBroodAbilityBase, t) * sqrt_pressure;
        out.exp_mul = std::pow(kBroodExpBase, t);
        out.zenny_mul = std::pow(kBroodZennyBase, t);
        out.rate_bonus_pct = tier * kBroodRateBonusPerTierPct;
        out.pack_delta = tier / kBroodPackStepTiers;
        return out;
    }

    const auto u = static_cast<f64>(-tier);
    out.hp_mul = std::pow(kWhelpHpBase, u);
    out.ap_mul = std::pow(kWhelpCoreBase, u);
    out.core_stat_mul = out.ap_mul;
    out.def_mul = out.ap_mul;
    out.agi_mul = std::pow(kWhelpAgiBase, u);
    out.ability_mul = out.core_stat_mul;
    const f64 reward = std::max(kWhelpRewardFloor, std::pow(kWhelpRewardBase, u));
    out.exp_mul = reward;
    out.zenny_mul = reward;
    out.rate_bonus_pct = 0;
    out.pack_delta = 0;
    return out;
}

[[nodiscard]] inline f64 DragonTrialStatMultiplier(const DragonTrialProfile& profile, bool is_hp, bool is_ap,
                                                   bool is_agi, bool is_def = false) noexcept {
    if (is_hp) return profile.hp_mul;
    if (is_ap) return profile.ap_mul;
    if (is_def) return profile.def_mul;
    if (is_agi) return profile.agi_mul;
    return profile.core_stat_mul;
}

inline constexpr i32 kCouplingGrowthStepTiers = 4;
inline constexpr i32 kCouplingGrowthMaxBonusPct = 4;
inline constexpr f64 kCouplingHealPerTier = 0.015;
inline constexpr f64 kCouplingHealMaxBonus = 0.24;
inline constexpr f64 kCouplingBuffPerTierPct = 0.75;
inline constexpr f64 kCouplingBuffMaxBonusPct = 12.0;
inline constexpr f64 kCouplingRegenPerTier = 0.02;
inline constexpr f64 kCouplingRegenMaxBonus = 0.20;
inline constexpr f64 kCouplingClassicCurveAdj = 0.85;

struct DynamicDifficultyCoupling {
    i32 growth_bonus_pct = 0;
    f64 heal_item_mult = 1.0;
    f64 buff_dt_bonus_pct = 0.0;
    f64 regen_dt_mult = 1.0;
};

// Bounded positive Dragon Trial coupling keeping party growth, heals, buffs, and regen viable at DT+12/+16.
[[nodiscard]] inline DynamicDifficultyCoupling EvalDynamicDifficultyCoupling(i32 dragon_trial,
                                                                             bool is_classic = false) noexcept {
    DynamicDifficultyCoupling out{};
    if (dragon_trial <= kDragonTrialNeutral) return out;
    const i32 pos_dt = std::min(dragon_trial, kDragonTrialMaxPreset);
    const auto dt_f = static_cast<f64>(pos_dt);
    const f64 curve_adj = is_classic ? kCouplingClassicCurveAdj : 1.0;
    out.growth_bonus_pct = std::min(kCouplingGrowthMaxBonusPct, pos_dt / kCouplingGrowthStepTiers);
    out.heal_item_mult = 1.0 + (std::min(kCouplingHealMaxBonus, kCouplingHealPerTier * dt_f) * curve_adj);
    out.buff_dt_bonus_pct = std::min(kCouplingBuffMaxBonusPct, kCouplingBuffPerTierPct * dt_f) * curve_adj;
    out.regen_dt_mult = 1.0 + std::min(kCouplingRegenMaxBonus, kCouplingRegenPerTier * dt_f);
    return out;
}

} // namespace bof3::systems
