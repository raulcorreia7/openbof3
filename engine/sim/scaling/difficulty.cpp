#include <engine/sim/scaling/formulas.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>

namespace sim::scaling {

int EvalWorldTierLevelBias(int raw_tier, int party_avg_level) noexcept {
    const int tier = std::clamp(raw_tier, kWorldTierMin, kWorldTierMax);
    if (tier == kWorldTierNeutral) {
        return 0;
    }
    const int lvl = std::max(1, party_avg_level);
    const int extra = (tier * std::max(0, lvl - 20)) / kPercent;
    return tier + extra;
}

int EvalDragonTrialTargetLevel(int base_level, int party_avg_level, int world_tier) noexcept {
    if (base_level <= 0 || party_avg_level <= 0) {
        return base_level;
    }
    const int tier = std::clamp(world_tier, kWorldTierMin, kWorldTierMax);
    if (tier == kWorldTierNeutral) {
        return base_level;
    }
    const int tier_bias = EvalWorldTierLevelBias(tier, party_avg_level);
    const int target = std::max(base_level, party_avg_level + tier_bias);
    return std::clamp(target, 1, kEnemyLevelCap);
}

std::array<core::u8, kEncounterSlotCount> ApplySpawnChanceDelta(int delta) noexcept {
    constexpr std::array<int, kEncounterSlotCount> kShrinkStep = {0, 3, 5, 4, 4, 4, 4, 4};
    constexpr int kMaxDeltaMag = 16;
    constexpr int kBoostSlotStart = 3;
    constexpr core::u8 kFullChance = 0x10U;
    std::array<core::u8, kEncounterSlotCount> chances = kClassicEncounterSpawnChances;
    chances[0] = kFullChance;
    if (delta < 0) {
        const int mag = std::min(-delta, kMaxDeltaMag);
        for (core::usize i = 1U; i < chances.size(); ++i) {
            const int base = static_cast<int>(kClassicEncounterSpawnChances[i]);
            chances[i] =
                static_cast<core::u8>(std::clamp(base - (mag * kShrinkStep[i]), 0, static_cast<int>(kFullChance)));
        }
        return chances;
    }
    const int boost = std::min<int>(delta, kMaxDeltaMag);
    for (core::usize i = kBoostSlotStart; i < chances.size(); ++i) {
        const int base = static_cast<int>(kClassicEncounterSpawnChances[i]);
        chances[i] = static_cast<core::u8>(std::clamp(base + (boost * 2), 0, static_cast<int>(kFullChance)));
    }
    return chances;
}

std::array<core::u8, kEncounterSlotCount> ComputeEncounterSpawnChances(int /*scaling_mode*/, int /*level_offset*/,
                                                                       int /*level_target*/, int /*party_avg_level*/,
                                                                       int world_tier,
                                                                       int enemy_pack_scaling) noexcept {
    const int pack = std::clamp(enemy_pack_scaling, kEnemyPackOff, kMaxEnemyPackScaling);
    if (pack == kEnemyPackOff) {
        return kClassicEncounterSpawnChances;
    }
    if (pack == kEnemyPackAdaptive) {
        const int wt = std::clamp(world_tier, kWorldTierMin, kWorldTierMax);
        if (wt == 0) return kClassicEncounterSpawnChances;
        constexpr core::usize kTaperSlotStart = 3u;
        constexpr core::u8 kFullChance = 0x10u;
        constexpr std::array<int, 5u> kAdaptiveSlotCeilings{14, 13, 11, 9, 7};
        std::array<core::u8, kEncounterSlotCount> chances = kClassicEncounterSpawnChances;
        chances[0] = kFullChance;
        const double frac = static_cast<double>(wt) / static_cast<double>(kWorldTierMax);
        for (core::usize i = kTaperSlotStart; i < chances.size(); ++i) {
            const int base = static_cast<int>(kClassicEncounterSpawnChances[i]);
            const int ceil_v = kAdaptiveSlotCeilings[i - kTaperSlotStart];
            const int tapered = base + static_cast<int>(std::llround(static_cast<double>(ceil_v - base) * frac));
            chances[i] = static_cast<core::u8>(std::clamp(tapered, base, ceil_v));
        }
        return chances;
    }
    return pack == 0 ? kClassicEncounterSpawnChances : ApplySpawnChanceDelta(pack);
}

int RollDynamicReinforcementCount(int world_tier, int enemy_pack_scaling, core::u64 battle_seed) noexcept {
    constexpr int kMaxFixedReinforcements = 7;
    constexpr core::u64 kSplitMixGamma = 0x9E3779B97F4A7C15ULL;
    constexpr core::u64 kSplitMixMul1 = 0xBF58476D1CE4E5B9ULL;
    constexpr core::u64 kSplitMixMul2 = 0x94D049BB133111EBULL;
    const int pack = std::clamp(enemy_pack_scaling, kEnemyPackOff, kMaxEnemyPackScaling);
    if (pack == kEnemyPackOff) return 0;
    if (pack != kEnemyPackAdaptive) return std::min(pack, kMaxFixedReinforcements);

    const int wt = std::clamp(world_tier, kWorldTierMin, kWorldTierMax);
    if (wt <= 0) return 0;

    constexpr unsigned kSplitMixShift1 = 30u;
    constexpr unsigned kSplitMixShift2 = 27u;
    constexpr unsigned kSplitMixShift3 = 31u;
    constexpr int kWtBand1Max = 4;
    constexpr int kWtBand2Max = 9;
    constexpr int kWtBand3Max = 14;
    constexpr core::usize kThresholdCount = 3u;
    constexpr int kMaxTierReinforcements = 3;
    constexpr std::array<core::u64, kThresholdCount> kBand1Thresholds{55u, 90u, 100u};
    constexpr std::array<core::u64, kThresholdCount> kBand2Thresholds{30u, 75u, 95u};
    constexpr std::array<core::u64, kThresholdCount> kBand3Thresholds{20u, 55u, 85u};
    constexpr std::array<core::u64, kThresholdCount> kBand4Thresholds{15u, 40u, 75u};

    core::u64 z = (battle_seed ^ (static_cast<core::u64>(wt) * kSplitMixGamma)) + kSplitMixGamma;
    z = (z ^ (z >> kSplitMixShift1)) * kSplitMixMul1;
    z = (z ^ (z >> kSplitMixShift2)) * kSplitMixMul2;
    const core::u64 roll = (z ^ (z >> kSplitMixShift3)) % static_cast<core::u64>(kPercent);

    if (wt <= kWtBand1Max) {
        if (roll < kBand1Thresholds[0]) return 0;
        return roll < kBand1Thresholds[1] ? 1 : 2;
    }
    const auto pick_count = [roll](const std::array<core::u64, kThresholdCount>& thresholds) noexcept {
        if (roll < thresholds[0]) return 0;
        if (roll < thresholds[1]) return 1;
        if (roll < thresholds[2]) return 2;
        return kMaxTierReinforcements;
    };
    if (wt <= kWtBand2Max) return pick_count(kBand2Thresholds);
    if (wt <= kWtBand3Max) return pick_count(kBand3Thresholds);
    return pick_count(kBand4Thresholds);
}

core::i64 ScalePercentRound(core::i64 value, core::i64 percent, core::i64 ceiling) noexcept {
    if (value <= 0) {
        return value;
    }
    if (percent <= 0) {
        return 0;
    }
    if (percent == kPercent) {
        return std::min(value, ceiling);
    }
    constexpr core::i64 kHalf = kPercent / 2;
    if (value > (std::numeric_limits<core::i64>::max() - kHalf) / percent) {
        return ceiling;
    }
    const core::i64 scaled = (value * percent + kHalf) / kPercent;
    return scaled > ceiling ? ceiling : scaled;
}

core::i64 ScalePercentRoundPositive(core::i64 value, core::i64 percent, core::i64 ceiling) noexcept {
    if (value <= 0) {
        return value;
    }
    if (percent <= 0) {
        return 1;
    }
    const core::i64 scaled = ScalePercentRound(value, percent, ceiling);
    return scaled < 1 ? 1 : scaled;
}

core::i32 PartyEdgePercent(core::i32 setting_pct) noexcept {
    if (setting_pct <= 0) {
        return 0;
    }
    const auto mag = static_cast<core::i64>(setting_pct);
    constexpr core::i64 kHalf = kPercent / 2;
    if (mag > (std::numeric_limits<core::i64>::max() - kHalf) / kPartyEdgeMaxPct) {
        return kPartyEdgeMaxPct;
    }
    const core::i64 edge = (mag * kPartyEdgeMaxPct + kHalf) / kPercent;
    return static_cast<core::i32>(std::min<core::i64>(edge, kPartyEdgeMaxPct));
}

core::i64 ApplyPartyFactor(core::i64 sym_val, core::i64 factor) noexcept {
    if (sym_val <= 0 || factor == kPercent) {
        return sym_val;
    }
    if (factor <= 0) {
        return 0;
    }
    constexpr core::i64 kHalf = kPercent / 2;
    if (sym_val > (std::numeric_limits<core::i64>::max() - kHalf) / factor) {
        return std::numeric_limits<core::i64>::max();
    }
    return (sym_val * factor + kHalf) / kPercent;
}

core::i64 ApplyPartyEdge(core::i64 sym_pct, bool is_party, core::i32 setting_pct) noexcept {
    if (!is_party || sym_pct <= 0) {
        return sym_pct;
    }
    const core::i32 edge = PartyEdgePercent(setting_pct);
    return edge <= 0 ? sym_pct : ApplyPartyFactor(sym_pct, kPercent + edge);
}

core::i64 ApplyPartyDrainEdge(core::i64 sym_val, bool is_party, core::i32 setting_pct) noexcept {
    if (!is_party || sym_val <= 0) {
        return sym_val;
    }
    const core::i32 edge = PartyEdgePercent(setting_pct);
    return edge <= 0 ? sym_val : ApplyPartyFactor(sym_val, kPercent - edge);
}

core::i64 EvalAbilityStatAxis(const CombatStatBlock& stats, AbilityStatAxis axis) noexcept {
    switch (axis) {
    case AbilityStatAxis::MaxHp:
        return stats.max_hp / kCoreStatHpDivisor;
    case AbilityStatAxis::MaxAp:
        return stats.max_ap;
    case AbilityStatAxis::Power:
        return stats.power;
    case AbilityStatAxis::Defense:
        return stats.defense;
    case AbilityStatAxis::Agility:
        return stats.agility;
    case AbilityStatAxis::Intelligence:
        return stats.intelligence;
    case AbilityStatAxis::Level:
        return stats.level;
    case AbilityStatAxis::None:
    default:
        return 0;
    }
}

core::i64 EvalCompositeStat(const CombatStatBlock& stats, AbilityStatAxis primary, AbilityStatAxis secondary) noexcept {
    if (primary == AbilityStatAxis::None && secondary == AbilityStatAxis::None) {
        return stats.power + (stats.agility / kSkillAgiHalfDivisor);
    }
    const core::i64 first = EvalAbilityStatAxis(stats, primary);
    if (secondary == AbilityStatAxis::None || secondary == primary) {
        return first;
    }
    return first + (EvalAbilityStatAxis(stats, secondary) / kSkillAgiHalfDivisor);
}

core::i64 ApplySpellCritDamage(core::i64 damage, core::i64 cap, core::i64 crit_dmg_pct) noexcept {
    if (damage <= 0) {
        return damage;
    }
    const core::i64 ceiling = cap > 0 ? cap : kDamageCapUncapped;
    const core::i64 pct = crit_dmg_pct > kPercent ? crit_dmg_pct : kSpellCritDamagePercent;
    return ScalePercentRoundPositive(damage, pct, ceiling);
}

core::i64 ComposeScaleMultipliers(core::i64 base, core::i64 mult_pct_a, core::i64 mult_pct_b, core::i64 cap) noexcept {
    if (base <= 0) {
        return base;
    }
    const core::i64 step_a = ScalePercentRoundPositive(base, mult_pct_a, cap);
    return ScalePercentRoundPositive(step_a, mult_pct_b, cap);
}

} // namespace sim::scaling
