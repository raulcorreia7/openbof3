#pragma once

// Signed Dragon Trial scaling profile:
//   tier < 0   : Whelp V..I (-5..-1, relaxed play)
//   tier == 0  : Standard (0, exact 1.0x identity at any party level)
//   tier 1..12 : Brood I..XII (+1..+12, escalating challenge)
//   tier 13..16: Kaiser XIII..XVI (+13..+16 default UI; unbounded compound scaling)

#include <engine/base/scalars.hpp>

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
inline constexpr f64 kBossHpExponent = 1.30;
inline constexpr f64 kBossApExponent = 0.96;
inline constexpr f64 kBossCoreStatExponent = 0.97;
inline constexpr f64 kBossDefenseExponent = 0.88;
inline constexpr f64 kBossAgiExponent = 0.62;
inline constexpr f64 kBossIntExponent = 0.95;
inline constexpr f64 kBossAbilityExponent = 0.50;
inline constexpr f64 kBossTrialBonusPerTier = 0.03;
inline constexpr f64 kBossRewardBonusFactor = 1.25;
inline constexpr f64 kBroodHpBase = 1.22;
inline constexpr f64 kBroodApBase = 1.12;
inline constexpr f64 kBroodCoreBase = 1.10;
inline constexpr f64 kBroodAgiBase = 1.04;
inline constexpr f64 kBroodExpBase = 1.18;
inline constexpr f64 kBroodZennyBase = 1.15;
inline constexpr i32 kBroodRateBonusPerTierPct = 8;
inline constexpr i32 kBroodPackStepTiers = 4;

inline constexpr f64 kWhelpHpBase = 0.82;
inline constexpr f64 kWhelpCoreBase = 0.88;
inline constexpr f64 kWhelpAgiBase = 0.94;
inline constexpr f64 kWhelpRewardBase = 0.92;
inline constexpr f64 kWhelpRewardFloor = 0.65;

inline constexpr i32 kTrialRampStartLevel = 50;
inline constexpr i32 kTrialLegacyCapLevel = 99;
inline constexpr f64 kTrialRampSpan = 49.0;
inline constexpr f64 kTrialRampPeak = 0.15;
inline constexpr f64 kTrialPost99LogScale = 0.45;
inline constexpr f64 kTrialPost99LevelStep = 25.0;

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
                                                    i32 max_level = kTrialLegacyCapLevel) noexcept {
    if (tier <= kDragonTrialNeutral || party_avg_level <= kTrialRampStartLevel) return 1.0;
    const i32 capped_lvl = std::min(party_avg_level, kTrialLegacyCapLevel);
    const f64 ramp_t = static_cast<f64>(capped_lvl - kTrialRampStartLevel) / kTrialRampSpan;
    const f64 tier_weight = static_cast<f64>(tier) / static_cast<f64>(kDragonTrialMaxPreset);
    f64 pressure = 1.0 + (kTrialRampPeak * ramp_t * tier_weight);
    if (max_level > kTrialLegacyCapLevel && party_avg_level > kTrialLegacyCapLevel) {
        const f64 over = static_cast<f64>(party_avg_level - kTrialLegacyCapLevel) / kTrialPost99LevelStep;
        const f64 log_weight = 0.5 + (0.5 * tier_weight);
        pressure *= 1.0 + (kTrialPost99LogScale * std::log(1.0 + over) * log_weight);
    }
    return pressure;
}

// Computes a DragonTrialProfile with zero clamps on positive Brood/Kaiser tiers.
[[nodiscard]] inline DragonTrialProfile EvalDragonTrialProfile(i32 tier, i32 party_avg_level = 1,
                                                               i32 max_level = kTrialLegacyCapLevel) noexcept {
    DragonTrialProfile out{};
    out.tier = tier;
    if (tier == kDragonTrialNeutral) return out;

    if (tier > kDragonTrialNeutral) {
        const auto t = static_cast<f64>(tier);
        const f64 pressure = EvalDragonTrialProgression(tier, party_avg_level, max_level);
        out.progression_mul = pressure;
        out.hp_mul = std::pow(kBroodHpBase, t) * pressure;
        out.ap_mul = std::pow(kBroodApBase, t) * pressure;
        out.core_stat_mul = std::pow(kBroodCoreBase, t) * pressure;
        out.agi_mul = std::pow(kBroodAgiBase, t) * pressure;
        out.ability_mul = out.core_stat_mul;
        out.exp_mul = std::pow(kBroodExpBase, t) * pressure;
        out.zenny_mul = std::pow(kBroodZennyBase, t) * pressure;
        out.rate_bonus_pct = tier * kBroodRateBonusPerTierPct;
        out.pack_delta = tier / kBroodPackStepTiers;
        return out;
    }

    const auto u = static_cast<f64>(-tier);
    out.hp_mul = std::pow(kWhelpHpBase, u);
    out.ap_mul = std::pow(kWhelpCoreBase, u);
    out.core_stat_mul = out.ap_mul;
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
                                                   bool is_agi) noexcept {
    if (is_hp) return profile.hp_mul;
    if (is_ap) return profile.ap_mul;
    if (is_agi) return profile.agi_mul;
    return profile.core_stat_mul;
}

} // namespace bof3::systems
