#include <engine/sim/scaling/formulas.hpp>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>

namespace sim::scaling {
int AreaPresetOffset(int mode, bool& matched) noexcept {
    for (const ModeValue& entry : kAreaScalingPresets) {
        if (entry.mode == mode) {
            matched = true;
            return entry.value;
        }
    }
    matched = false;
    return 0;
}

int AreaPresetOffset(int mode) noexcept {
    bool matched = false;
    return AreaPresetOffset(mode, matched);
}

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

core::i64 EvalTrueHit2RN(core::i64 pct) noexcept {
    constexpr core::i64 kHalfPercent = kPercent / 2;
    constexpr core::i64 kQuarterPercent = kPercent / 4;
    const core::i64 p = std::clamp<core::i64>(pct, 0, kPercent);
    if (p <= kHalfPercent) {
        return ((p * p) + kQuarterPercent) / kHalfPercent;
    }
    const core::i64 inv = kPercent - p;
    return kPercent - (((inv * inv) + kQuarterPercent) / kHalfPercent);
}

core::i64 EvalTrueHitAboveHalf(core::i64 pct) noexcept {
    constexpr core::i64 kHalfPercent = kPercent / 2;
    const core::i64 p = std::clamp<core::i64>(pct, 0, kPercent);
    return p > kHalfPercent ? EvalTrueHit2RN(p) : p;
}

DifficultyScalingState NormalizeDifficultyScalingState(DifficultyScalingState s) noexcept {
    s.mode = std::clamp(s.mode, kDifficultyModeOff, kMaxDifficultyMode);
    s.world_tier = std::clamp(s.world_tier, kWorldTierMin, kWorldTierMax);
    s.director = std::clamp(s.director, kDirectorOff, kMaxDirectorMode);
    s.monster_level_scaling = std::clamp(s.monster_level_scaling, kAreaScalingOff, kAreaScalingCustom);
    s.monster_level_offset = std::clamp(s.monster_level_offset, kAreaScalingOffsetMin, kAreaScalingOffsetMax);
    s.monster_level_target = std::clamp(s.monster_level_target, kAreaScalingTargetMin, kAreaScalingTargetMax);

    if (s.mode == kDifficultyModeDragonTrial) {
        s.monster_level_scaling = kAreaScalingOff;
        return s;
    }
    if (s.mode == kDifficultyModeEnemyLevel) {
        s.world_tier = kWorldTierNeutral;
        s.director = kDirectorOff;
        return s;
    }
    if (s.world_tier != kWorldTierNeutral) {
        s.mode = kDifficultyModeDragonTrial;
        s.monster_level_scaling = kAreaScalingOff;
        return s;
    }
    if (s.monster_level_scaling > kAreaScalingOff) {
        s.mode = kDifficultyModeEnemyLevel;
        s.world_tier = kWorldTierNeutral;
        s.director = kDirectorOff;
        return s;
    }
    if (s.director != kDirectorOff) {
        s.mode = kDifficultyModeDragonTrial;
        s.monster_level_scaling = kAreaScalingOff;
        return s;
    }
    return s;
}

DifficultyScalingState TransitionDifficultyMode(DifficultyScalingState s, int next_mode) noexcept {
    s.mode = std::clamp(next_mode, kDifficultyModeOff, kMaxDifficultyMode);
    if (s.mode == kDifficultyModeOff) {
        s.world_tier = kWorldTierNeutral;
        s.director = kDirectorOff;
        s.monster_level_scaling = kAreaScalingOff;
        return s;
    }
    if (s.mode == kDifficultyModeDragonTrial) {
        s.monster_level_scaling = kAreaScalingOff;
        if (s.world_tier == kWorldTierNeutral) {
            s.world_tier = 1;
        }
        return s;
    }
    s.world_tier = kWorldTierNeutral;
    s.director = kDirectorOff;
    if (s.monster_level_scaling <= kAreaScalingOff) {
        s.monster_level_scaling = kAreaScalingClose;
        s.monster_level_offset = AreaPresetOffset(kAreaScalingClose);
        s.monster_level_target = 0;
    }
    return s;
}

DifficultyScalingState TransitionDragonTrialTier(DifficultyScalingState s, int tier) noexcept {
    s.world_tier = std::clamp(tier, kWorldTierMin, kWorldTierMax);
    if (s.world_tier != kWorldTierNeutral) {
        s.mode = kDifficultyModeDragonTrial;
        s.monster_level_scaling = kAreaScalingOff;
    } else if (s.director == kDirectorOff && s.mode == kDifficultyModeDragonTrial) {
        s.mode = kDifficultyModeOff;
    }
    return s;
}

DifficultyScalingState TransitionDragonTrialDirector(DifficultyScalingState s, int director) noexcept {
    s.director = std::clamp(director, kDirectorOff, kMaxDirectorMode);
    if (s.director != kDirectorOff) {
        s.mode = kDifficultyModeDragonTrial;
        s.monster_level_scaling = kAreaScalingOff;
    } else if (s.world_tier == kWorldTierNeutral && s.mode == kDifficultyModeDragonTrial) {
        s.mode = kDifficultyModeOff;
    }
    return s;
}

DifficultyScalingState TransitionEnemyLevelPreset(DifficultyScalingState s, int preset) noexcept {
    s.monster_level_scaling = std::clamp(preset, kAreaScalingOff, kAreaScalingCustom);
    if (s.monster_level_scaling > kAreaScalingOff) {
        s.mode = kDifficultyModeEnemyLevel;
        s.world_tier = kWorldTierNeutral;
        s.director = kDirectorOff;
    }
    bool is_preset = false;
    const int offset = AreaPresetOffset(s.monster_level_scaling, is_preset);
    if (is_preset) {
        s.monster_level_offset = offset;
        s.monster_level_target = 0;
    }
    return s;
}

DifficultyScalingState TransitionEnemyLevelOffset(DifficultyScalingState s, int offset) noexcept {
    s.monster_level_offset = std::clamp(offset, kAreaScalingOffsetMin, kAreaScalingOffsetMax);
    if (s.monster_level_scaling != kAreaScalingOff) {
        bool is_preset = false;
        const int preset_offset = AreaPresetOffset(s.monster_level_scaling, is_preset);
        if (!is_preset || s.monster_level_target > 0 || s.monster_level_offset != preset_offset) {
            s.monster_level_scaling = kAreaScalingCustom;
        }
    }
    return s;
}

DifficultyScalingState TransitionEnemyLevelTarget(DifficultyScalingState s, int target) noexcept {
    s.monster_level_target = std::clamp(target, kAreaScalingTargetMin, kAreaScalingTargetMax);
    if (s.monster_level_target > 0 && s.monster_level_scaling != kAreaScalingOff) {
        s.monster_level_scaling = kAreaScalingCustom;
    }
    return s;
}

int AreaScalingDelta(int scaling_mode, int level_offset, int level_target, int party_avg_level) noexcept {
    if (scaling_mode <= kAreaScalingOff) {
        return 0;
    }
    if (scaling_mode == kAreaScalingCustom) {
        if (level_target > 0) {
            const core::i64 diff = static_cast<core::i64>(level_target) - static_cast<core::i64>(party_avg_level);
            return static_cast<int>(std::clamp<core::i64>(diff, kAreaScalingOffsetMin, kAreaScalingOffsetMax));
        }
        return level_offset;
    }
    return AreaPresetOffset(scaling_mode);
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

int ComputeScalingScoutnforcementCount(int /*scaling_mode*/, int /*level_offset*/, int /*level_target*/,
                                       int /*party_avg_level*/, int world_tier, int enemy_pack_scaling) noexcept {
    constexpr int kMaxScoutnforcementCount = 7;
    const int pack = std::clamp(enemy_pack_scaling, kEnemyPackOff, kMaxEnemyPackScaling);
    if (pack == kEnemyPackOff) {
        return 0;
    }
    if (pack == kEnemyPackAdaptive) {
        const int wt = std::clamp(world_tier, kWorldTierMin, kWorldTierMax);
        return wt > 0 ? std::min(kEnemyPackSwarm, wt / kWorldTierPosPackDivisor) : 0;
    }
    return std::min(pack, kMaxScoutnforcementCount);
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

int FieldRegenPresetPercent(int mode, bool& matched) noexcept {
    for (const ModeValue& entry : kFieldStepRegenPresets) {
        if (entry.mode == mode) {
            matched = true;
            return entry.value;
        }
    }
    matched = false;
    return 0;
}

int EffectiveFieldRegenPercent(int mode, int custom_percent) noexcept {
    if (mode == kFieldStepRegenOff) {
        return 0;
    }
    if (mode == kFieldStepRegenCustom) {
        return custom_percent;
    }
    bool matched = false;
    const int preset_percent = FieldRegenPresetPercent(mode, matched);
    if (!matched) {
        return 0;
    }
    return custom_percent != 0 ? custom_percent : preset_percent;
}

int SelectHarmonicSpeedIndex(int base_idx, int speed_pct, int& accum, int min_idx, int max_idx) noexcept {
    if (speed_pct == kPercent) {
        return base_idx;
    }
    const auto idx_pct_x2 = [base_idx](int idx) noexcept -> core::i64 {
        const int shift = idx - base_idx;
        constexpr core::i64 kBaseX2 = kPercent * 2;
        return shift >= 0 ? (kBaseX2 << shift) : (kBaseX2 >> (-shift));
    };
    const core::i64 s = static_cast<core::i64>(speed_pct) * 2;
    const core::i64 min_pct_x2 = idx_pct_x2(min_idx);
    const core::i64 max_pct_x2 = idx_pct_x2(max_idx);
    if (s <= min_pct_x2) {
        return min_idx;
    }
    if (s >= max_pct_x2) {
        return max_idx;
    }
    int lo_idx = min_idx;
    core::i64 lo_x2 = min_pct_x2;
    while (lo_idx + 1 < max_idx && lo_x2 * 2 <= s) {
        ++lo_idx;
        lo_x2 *= 2;
    }
    const int hi_idx = lo_idx + 1;
    if (s == lo_x2) {
        return lo_idx;
    }
    const core::i64 next_acc = static_cast<core::i64>(accum) + (2 * (s - lo_x2));
    if (next_acc >= s) {
        accum = static_cast<int>(next_acc - s);
        return hi_idx;
    }
    accum = static_cast<int>(next_acc);
    return lo_idx;
}

core::i64 EvalClassicPhysicalDamage(core::i64 attacker_pwr, core::i64 defender_def, core::u32 roll_index,
                                    int element_mod_pct, bool low_bit_bonus) noexcept {
    constexpr core::i64 kScaleBase = 0x100;
    constexpr core::i64 kScaleStepDiv = 0x3E800;
    constexpr core::i64 kScaleStepShift = 17;
    constexpr core::i64 kScaleMin = 0xCD;
    constexpr core::i64 kHalfByte = 0x80;
    constexpr core::i64 kByteMask = 0xFF;
    constexpr std::array<core::i64, 8> kPhysMul = {218, 230, 243, 256, 269, 282, 294, 307};

    core::i64 dmg = std::max<core::i64>(0, attacker_pwr - defender_def);
    if (low_bit_bonus) {
        dmg += 1;
    }
    core::i64 fixed = dmg << kClassicDamageScaleShift;
    core::i64 value = (kScaleBase - ((fixed / kScaleStepDiv) << kScaleStepShift)) >> kClassicDamageScaleShift;
    value = std::max(value, kScaleMin);
    const core::i64 mul = kPhysMul[static_cast<core::usize>(roll_index) & kClassicDamageVarianceMask];
    fixed = (((fixed * value) >> kClassicDamageScaleShift) * mul) >> kClassicDamageScaleShift;
    if (element_mod_pct != kPercent) {
        fixed = (fixed * element_mod_pct) / kPercent;
    }
    if ((fixed & kByteMask) >= kHalfByte) {
        fixed += kScaleBase;
    }
    return fixed >> kClassicDamageScaleShift;
}

core::i64 EvalClassicMagicDamage(core::i64 base_value, core::i64 attacker_int, core::i64 defender_int,
                                 core::u32 roll_index, int element_mod_pct) noexcept {
    if (base_value <= 0) {
        return 0;
    }
    const core::i64 scale = (std::max<core::i64>(0, attacker_int) + kPercent) * kPercent;
    core::i64 damage = (base_value * scale) / kPercent;
    const core::i64 def_mult = std::max<core::i64>(
        kClassicMagicDefFloorPct, kPercent - (std::max<core::i64>(0, defender_int) / kClassicMagicDefDivisor));
    damage = (damage * def_mult) / kPercent;
    damage = (damage * element_mod_pct) / kPercent;
    const core::i64 var = kClassicDamageVariance[static_cast<core::usize>(roll_index) & kClassicDamageVarianceMask];
    return (damage * var) / kClassicMagicScaleDenom;
}

core::i32 EvalFormationBonusDelta(int formation, int slot, FormationBonusKind kind, core::i32 syn) noexcept {
    struct FormationBonusRule {
        BattleFormationId formation;
        int required_slot;
        FormationBonusKind kind;
        bool use_half;
        bool negative;
    };

    constexpr int kAnySlot = -1;
    constexpr int kRefugeRegenSlot = 2;
    constexpr int kPercentHalf = 50;
    constexpr std::array<FormationBonusRule, 6> kRules = {{
        {BattleFormationId::Attack, 0, FormationBonusKind::Offense, false, false},
        {BattleFormationId::Defense, kAnySlot, FormationBonusKind::Defense, true, true},
        {BattleFormationId::Chain, kAnySlot, FormationBonusKind::Offense, true, false},
        {BattleFormationId::Magic, kAnySlot, FormationBonusKind::Magic, false, false},
        {BattleFormationId::Refuge, kRefugeRegenSlot, FormationBonusKind::Heal, false, false},
        {BattleFormationId::Refuge, kRefugeRegenSlot, FormationBonusKind::Regen, false, false},
    }};
    const core::i32 half = std::max<core::i32>(1, syn / 2);
    for (const FormationBonusRule& rule : kRules) {
        if (static_cast<int>(rule.formation) != formation || rule.kind != kind) {
            continue;
        }
        if (rule.required_slot != kAnySlot && rule.required_slot != slot) {
            continue;
        }
        const core::i32 mag = rule.use_half ? half : syn;
        return rule.negative ? -std::min<core::i32>(mag, kPercentHalf) : mag;
    }
    return 0;
}

core::i64 SoftCap(core::i64 raw, core::i64 soft_cap, core::i32 post_cap_efficiency_pct, core::i32 full) noexcept {
    if (raw <= 0) {
        return 0;
    }
    if (full <= 0 || soft_cap <= 0 || raw <= soft_cap || post_cap_efficiency_pct >= full) {
        return raw;
    }
    if (post_cap_efficiency_pct <= 0) {
        return soft_cap;
    }
    const core::i64 excess = raw - soft_cap;
    const auto eff = static_cast<core::i64>(post_cap_efficiency_pct);
    const core::i64 q = excess / full;
    const core::i64 r = excess % full;
    return soft_cap + (q * eff) + ((r * eff) / full);
}

core::i64 MultiplyCapped(core::i64 value, core::i64 multiplier, core::i64 ceiling) noexcept {
    if (value <= 0) {
        return value;
    }
    if (multiplier <= 0) {
        return 0;
    }
    if (multiplier == 1) {
        return ceiling > 0 ? std::min(value, ceiling) : value;
    }
    if (ceiling > 0 && value > ceiling / multiplier) {
        return ceiling;
    }
    if (value > std::numeric_limits<core::i64>::max() / multiplier) {
        return ceiling > 0 ? ceiling : std::numeric_limits<core::i64>::max();
    }
    const core::i64 product = value * multiplier;
    return ceiling > 0 ? std::min(product, ceiling) : product;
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

core::i64 ApplyLearnRatePercent(core::i64 denom, core::i32 pct) noexcept {
    constexpr core::i64 kMaxLearnDenom = 255;
    if (pct <= 0) {
        return 0;
    }
    if (pct == kPercent) {
        return denom <= 0 ? 0 : std::clamp<core::i64>(denom, 1, kMaxLearnDenom);
    }
    const auto wide = static_cast<core::i64>(pct);
    if (denom <= 0) {
        return 0;
    }
    const core::i64 half = wide / 2;
    const core::i64 num = denom > (std::numeric_limits<core::i64>::max() - half) / kPercent
                              ? std::numeric_limits<core::i64>::max()
                              : ((denom * kPercent) + half);
    return std::clamp<core::i64>(num / wide, 1, kMaxLearnDenom);
}

core::i64 ApplyEscapeRatePercent(core::i64 value, core::i32 pct) noexcept {
    if (pct <= 0) {
        return -1;
    }
    return pct == kPercent ? value : ScalePercentRound(value, pct, kEscapeCeiling);
}

core::i64 ApplyStealRatePercent(core::i64 value, core::i32 pct) noexcept {
    if (pct <= 0) {
        return 0;
    }
    return pct == kPercent ? value : ScalePercentRound(value, pct, kStealCeiling);
}

core::u64 StepFixedPointPool(core::u64& acc, core::u64 step_fp, core::u64 scale, core::u64 current, core::u64 max_val,
                             bool healing, core::u64 drain_floor) noexcept {
    if (scale == 0U || max_val == 0U || (healing && current >= max_val) || (!healing && current <= drain_floor)) {
        acc = 0U;
        return 0U;
    }
    core::u64 delta = (acc / scale) + (step_fp / scale);
    core::u64 rem = (acc % scale) + (step_fp % scale);
    if (rem >= scale) {
        ++delta;
        rem -= scale;
    }
    acc = rem;
    const core::u64 room = healing ? (max_val - current) : (current - drain_floor);
    return std::min(delta, room);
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

core::i64 ScaleRegenStep(const RegenScaleRequest& req) noexcept {
    if (req.kind == RegenKind::Equipment) {
        return ScaleEquipRegen(req.value, req.max_pool, req.percent, req.curve, req.world_tier, req.config);
    }
    if (req.accumulator == nullptr || req.max_pool <= 0) {
        return 0;
    }
    return static_cast<core::i64>(StepFixedPointPool(*req.accumulator, req.step_fp, req.fp_scale, req.current,
                                                     static_cast<core::u64>(req.max_pool), req.healing,
                                                     req.drain_floor));
}

core::i64 ScaleAdventureRate(const AdventureScaleRequest& req) noexcept {
    switch (req.kind) {
    case AdventureKind::CasinoPayout:
        return (req.value <= 0 || req.factor == 1) ? req.value : MultiplyCapped(req.value, req.factor, req.ceiling);
    case AdventureKind::FairyBuildPower:
        return (req.value <= 0 || req.factor <= 1) ? req.value : MultiplyCapped(req.value, req.factor, req.ceiling);
    case AdventureKind::FishingBiteChance:
        if (req.value <= 0 || req.factor == 1) {
            return req.value;
        }
        return req.factor <= 0
                   ? 0
                   : ScalingSystem::ClampResult(MultiplyCapped(req.value, req.factor, kFishingBiteChanceMax), 0,
                                                kFishingBiteChanceMax);
    case AdventureKind::DropChance:
        return MultiplyCapped(req.value, req.factor, kChanceCeiling);
    case AdventureKind::StealChance:
        return ApplyStealRatePercent(req.value, req.factor);
    case AdventureKind::LearnChance:
        return ApplyLearnRatePercent(req.value, req.factor);
    case AdventureKind::EscapeChance:
    default:
        return ApplyEscapeRatePercent(req.value, req.factor);
    }
}

core::i32 EvalPityThreshold(core::i32 base_chance, core::i32 ceiling, core::i32 misses, core::i32 step,
                            core::i32 max_misses) noexcept {
    if (ceiling <= 0) {
        return 0;
    }
    const core::i32 base = std::clamp(base_chance, 0, ceiling);
    if (max_misses <= 0 || misses <= 0) {
        return base;
    }
    if (misses >= max_misses) {
        return ceiling;
    }
    if (step <= 0) {
        return base;
    }
    const core::i64 adjusted = static_cast<core::i64>(base) + (static_cast<core::i64>(misses) * step);
    return static_cast<core::i32>(std::clamp<core::i64>(adjusted, 0, ceiling));
}

core::i64 EvalLearnDenomSchedule(core::i64 denom, int attempts, int guarantee_attempts, core::i64 start,
                                 int max_shift) noexcept {
    if (denom <= 1) {
        return denom;
    }
    if (attempts >= guarantee_attempts) {
        return 1;
    }
    const core::i64 shifted = start >> std::clamp(attempts, 0, max_shift);
    return std::max<core::i64>(1, shifted);
}

core::i64 EvalLearnDenomSmooth(core::i64 denom, int attempts) noexcept {
    constexpr int kSmoothGuaranteeAttempts = 4;
    constexpr int kSmoothMaxShift = 7;
    const core::i64 start = std::min<core::i64>(denom, std::max<core::i64>(1, ((denom * 2) + 2) / 3));
    return EvalLearnDenomSchedule(denom, attempts, kSmoothGuaranteeAttempts, start, kSmoothMaxShift);
}

core::i64 EvalLearnDenomPity(core::i64 denom, int attempts) noexcept {
    constexpr int kPityGuaranteeAttempts = 3;
    constexpr int kPityMaxShift = 3;
    const core::i64 start = std::min<core::i64>(std::max<core::i64>(1, (denom + 1) / 2), 8);
    return EvalLearnDenomSchedule(denom, attempts, kPityGuaranteeAttempts, start, kPityMaxShift);
}

core::i64 EvalLearnDenomFast(core::i64 denom, int attempts) noexcept {
    const core::i64 start = std::min<core::i64>(std::max<core::i64>(1, (denom + 3) / 4), 4);
    return EvalLearnDenomSchedule(denom, attempts, 2, start, 2);
}

core::i64 ComposeScaleMultipliers(core::i64 base, core::i64 mult_pct_a, core::i64 mult_pct_b, core::i64 cap) noexcept {
    if (base <= 0) {
        return base;
    }
    const core::i64 step_a = ScalePercentRoundPositive(base, mult_pct_a, cap);
    return ScalePercentRoundPositive(step_a, mult_pct_b, cap);
}

} // namespace sim::scaling
