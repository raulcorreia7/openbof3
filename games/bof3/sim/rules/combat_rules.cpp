#include <bof3/sim/rules/combat_rules.hpp>

#include <algorithm>
#include <limits>

namespace bof3::sim_rules {
namespace {

constexpr i64 kPercentFull = 100;
constexpr i64 kStatusHitThresholdBase = 50;
constexpr i64 kStatusHitThresholdMax = 100;
constexpr i64 kStatusHitRateBase = 125;
constexpr i64 kStatusHitRateMin = 50;
constexpr i32 kClassicScaleDenominator = 0x3E800;
constexpr i32 kClassicScaleMinFactor = 0xCD;
constexpr u8 kCommandAbility = 4u;
constexpr u8 kCommandItem = 5u;
constexpr u8 kDragonFormEvadeCritBonus = 0x16u;

[[nodiscard]] constexpr i64 SatAdd(i64 a, i64 b) noexcept {
    if (b > 0 && a > std::numeric_limits<i64>::max() - b) return std::numeric_limits<i64>::max();
    if (b < 0 && a < std::numeric_limits<i64>::min() - b) return std::numeric_limits<i64>::min();
    return a + b;
}

[[nodiscard]] constexpr i64 SatMul(i64 a, i64 b) noexcept {
    if (a == 0 || b == 0) return 0;
    const __int128 prod = static_cast<__int128>(a) * static_cast<__int128>(b);
    if (prod > std::numeric_limits<i64>::max()) return std::numeric_limits<i64>::max();
    if (prod < std::numeric_limits<i64>::min()) return std::numeric_limits<i64>::min();
    return static_cast<i64>(prod);
}

[[nodiscard]] constexpr i32 Shl32(i32 v, u32 shift) noexcept {
    return static_cast<i32>(static_cast<u32>(v) << shift);
}

[[nodiscard]] i64 RollBaseDamageInternal(const PhysicalDamageRequest& req, i64 effective_power, bool skip_reduction,
                                         DeterministicRng& rng, const RuleLimits& limits) noexcept {
    i64 damage = 0;
    if (req.attacker_is_player || !req.target_is_player) {
        damage = skip_reduction ? effective_power : (effective_power - req.target_defense);
        if (damage < 0) damage = 0;
        damage = SatAdd(damage, rng.Mask(1));
    } else {
        const i64 party_def = ComputePartyDefense(req.party_defenses, req.target_defense, limits);
        damage = skip_reduction ? effective_power
                                : (effective_power - (limits.IsClassic() ? (party_def & 0xFFFF) : party_def));
        i32 band = 0;
        if (limits.fix_enemy_chip_band) {
            band = static_cast<i32>(std::clamp<i64>(damage / -5, 0, 8));
            if (damage >= -4) band = 0;
            if (damage < -0x33) band = 8;
            if (damage < 0) damage = 0;
        } else {
            if (damage < 0) damage = 0;
            band = 0;
        }
        const i64 divisor = kEnemyChipBandDivisors[static_cast<usize>(std::clamp(band, 0, 8))];
        const i64 rand_style = rng.Mod(2);
        const i64 rand_low = rng.Mask(1);
        if (limits.IsClassic()) {
            i32 dmg32 = Shl32(static_cast<i32>(damage), 8u);
            const i32 lvl32 = Shl32(static_cast<i32>(req.attacker_level), 8u);
            const i32 style32 = Shl32(static_cast<i32>(rand_style + 2), 8u);
            const i32 div32 = Shl32(static_cast<i32>(divisor), 8u);
            dmg32 += static_cast<i32>((static_cast<u32>(lvl32) * static_cast<u32>(style32))) / div32;
            dmg32 >>= 8;
            dmg32 += static_cast<i32>(rand_low);
            damage = dmg32;
        } else {
            const i64 dmg_fp = SatMul(damage, 256);
            const i64 chip = SatMul(req.attacker_level * 256, rand_style + 2) / divisor;
            damage = SatAdd((SatAdd(dmg_fp, chip)) >> 8, rand_low);
        }
    }

    const i32 mult_roll = rng.Mask(7);
    return ScalePhysicalDamage(damage, mult_roll, req.element_mask, req.target_resistances, limits);
}

} // namespace

i64 ScaleStatValue(i64 stat, i64 percent, const RuleLimits& limits) noexcept {
    if (limits.IsClassic()) {
        i32 scaled = (static_cast<i32>(stat) * static_cast<i32>(percent)) / static_cast<i32>(kPercentFull);
        const i32 cap = static_cast<i32>(limits.max_stat > 0 ? limits.max_stat : RuleLimits::Classic1to1().max_stat);
        if (scaled >= cap + 1) scaled = cap;
        if (scaled < 0) scaled = 0;
        return scaled;
    }
    i64 scaled = SatMul(stat, percent) / kPercentFull;
    if (scaled < 0) scaled = 0;
    if (limits.max_stat > 0 && scaled > limits.max_stat) scaled = limits.max_stat;
    return scaled;
}

i64 ScalePercentValue(i64 base, i64 percent, const RuleLimits& limits) noexcept {
    if (limits.IsClassic()) {
        i32 scaled = (static_cast<i32>(base) * static_cast<i32>(percent)) / static_cast<i32>(kPercentFull);
        const i32 cap =
            static_cast<i32>(limits.max_damage > 0 ? limits.max_damage : RuleLimits::Classic1to1().max_damage);
        if (scaled >= cap + 1) scaled = cap;
        if (scaled < 0) scaled = 0;
        return scaled;
    }
    i64 scaled = SatMul(base, percent) / kPercentFull;
    if (scaled < 0) scaled = 0;
    if (limits.max_damage > 0 && scaled > limits.max_damage) scaled = limits.max_damage;
    return scaled;
}

i64 ScaleRateValue(i64 base, i64 percent) noexcept {
    i64 scaled = SatMul(base, percent) / kPercentFull;
    if (scaled >= 101) scaled = 100;
    if (scaled < 0) scaled = 0;
    return scaled;
}

i8 ClampStatMultiplierDelta(i8 current, i16 delta) noexcept {
    const i32 total = static_cast<i32>(current) + static_cast<i32>(delta);
    if (total >= 51) return 50;
    if (total < -25) return -25;
    return static_cast<i8>(total);
}

i16 SumElementDamageMultiplier(const std::array<u8, kResistanceSlotCount>& resistances, u16 element_mask) noexcept {
    i32 total = 0;
    for (usize i = 0u; i < 5u; ++i) {
        if ((element_mask & static_cast<u16>(1u << i)) != 0u) {
            const usize rank = std::min<usize>(resistances[i], kResistanceRankCount - 1u);
            total += kElementDamageRates[rank];
        }
    }
    return static_cast<i16>(total);
}

i16 GetSpecialElementDamageRate(const std::array<u8, kResistanceSlotCount>& resistances, u16 element_mask) noexcept {
    i32 value = 0;
    if ((element_mask & kElemPsionic) != 0u) {
        value = kElementDamageRates[std::min<usize>(resistances[6u], kResistanceRankCount - 1u)];
    }
    if ((element_mask & kElemStatus) != 0u) {
        value = kElementDamageRates[std::min<usize>(resistances[7u], kResistanceRankCount - 1u)];
    }
    if ((element_mask & kElemDeath) != 0u) {
        value = kElementDamageRates[std::min<usize>(resistances[8u], kResistanceRankCount - 1u)];
    }
    return static_cast<i16>(value);
}

i16 GetElementHitRate(const std::array<u8, kResistanceSlotCount>& resistances, u16 element_mask) noexcept {
    i32 value = 0;
    if ((element_mask & kElemPsionic) != 0u) {
        value = kElementHitRates[std::min<usize>(resistances[6u], kResistanceRankCount - 1u)];
    }
    if ((element_mask & kElemStatus) != 0u) {
        value = kElementHitRates[std::min<usize>(resistances[7u], kResistanceRankCount - 1u)];
    }
    if ((element_mask & kElemDeath) != 0u) {
        value = kElementHitRates[std::min<usize>(resistances[8u], kResistanceRankCount - 1u)];
    }
    if ((element_mask & (kElemPsionic | kElemStatus | kElemDeath)) == 0u) {
        return -1;
    }
    return static_cast<i16>(value);
}

i16 GetHolyHitRate(const std::array<u8, kResistanceSlotCount>& resistances, u16 rule_mask) noexcept {
    if ((rule_mask & kElemHoly) == 0u) return 0;
    return kHolyHitRates[std::min<usize>(resistances[5u], kResistanceRankCount - 1u)];
}

i64 ComputePartyDefense(Span<const i64> party_defenses, i64 target_defense, const RuleLimits& limits) noexcept {
    if (party_defenses.empty()) {
        return limits.IsClassic() ? static_cast<i64>(static_cast<u32>(target_defense) >> 1u) : (target_defense / 2);
    }
    if (limits.IsClassic()) {
        u32 total = 0u;
        for (const i64 d : party_defenses) total += static_cast<u32>(d);
        const u16 half = static_cast<u16>(total);
        const u32 mean = static_cast<u32>(half) / static_cast<u32>(party_defenses.size());
        return static_cast<i64>((mean + static_cast<u32>(target_defense)) >> 1u);
    }
    i64 total = 0;
    for (const i64 d : party_defenses) total = SatAdd(total, d);
    const i64 mean = total / static_cast<i64>(party_defenses.size());
    return SatAdd(mean, target_defense) / 2;
}

i64 ScalePhysicalDamage(i64 base_damage, i32 mult_roll, u16 element_mask,
                        const std::array<u8, kResistanceSlotCount>& target_resistances,
                        const RuleLimits& limits) noexcept {
    const usize roll_idx = static_cast<usize>(mult_roll & 7);
    if (limits.IsClassic()) {
        i32 damage = Shl32(static_cast<i32>(base_damage), 8u);
        i32 value = (0x100 - Shl32(damage / kClassicScaleDenominator, 17u)) >> 8;
        if (value < kClassicScaleMinFactor) value = kClassicScaleMinFactor;
        damage = static_cast<i32>(static_cast<u32>((damage * value) >> 8) *
                                  static_cast<u32>(kPhysicalDamageMultipliers[roll_idx])) >>
                 8;
        if ((element_mask & kElemFiveMask) != 0u) {
            const i16 elem = SumElementDamageMultiplier(target_resistances, element_mask);
            damage = (damage * elem) / static_cast<i32>(kPercentFull);
        }
        if ((element_mask & kElemHoly) != 0u) {
            const usize holy_idx = std::min<usize>(target_resistances[5u], kResistanceRankCount - 1u);
            damage = (damage * kHolyDamageResistanceRates[holy_idx]) / static_cast<i32>(kPercentFull);
        }
        if ((damage & 0xFF) >= 0x80) damage += 256;
        return static_cast<i16>(Shl32(damage, 8u) >> 16);
    }

    // UnlockedModern: 64-bit overflow-free fixed-point scaling with asymptotic 205/256 floor.
    const i64 dmg_fp = SatMul(base_damage, 256);
    const i64 slope_steps = dmg_fp / kClassicScaleDenominator;
    i64 factor = (256 - SatMul(slope_steps, 131072)) / 256;
    if (factor < kClassicScaleMinFactor) factor = kClassicScaleMinFactor;
    i64 scaled = SatMul((SatMul(dmg_fp, factor)) / 256, kPhysicalDamageMultipliers[roll_idx]) / 256;
    if ((element_mask & kElemFiveMask) != 0u) {
        const i64 elem = SumElementDamageMultiplier(target_resistances, element_mask);
        scaled = SatMul(scaled, elem) / kPercentFull;
    }
    if ((element_mask & kElemHoly) != 0u) {
        const usize holy_idx = std::min<usize>(target_resistances[5u], kResistanceRankCount - 1u);
        scaled = SatMul(scaled, kHolyDamageResistanceRates[holy_idx]) / kPercentFull;
    }
    if ((scaled & 0xFF) >= 0x80) scaled = SatAdd(scaled, 256);
    return scaled >> 8;
}

PhysicalDamageResult ComputePhysicalDamage(const PhysicalDamageRequest& req, DeterministicRng& rng,
                                           const RuleLimits& limits) noexcept {
    PhysicalDamageResult out{};
    i64 power = req.attacker_power;
    if (req.attacker_power_boost) {
        if (req.attacker_is_player || limits.fix_enemy_focus_stack) {
            const i64 boost = SatMul(power, req.attacker_focus_counter) >> 1;
            power = limits.IsClassic() ? static_cast<u16>(static_cast<u32>(power) + static_cast<u32>(boost))
                                       : SatAdd(power, boost);
        } else {
            const i64 boost = SatMul(power, req.attacker_focus_counter) >> 1;
            power = limits.IsClassic() ? static_cast<u16>(boost) : boost;
        }
    }

    i64 damage = RollBaseDamageInternal(req, power, false, rng, limits);

    if (req.attacker_is_player && !req.target_is_player) {
        if (req.demon_slayer_bonus) {
            damage = limits.IsClassic() ? static_cast<i16>(damage * 2) : SatMul(damage, 2);
        }
        if (req.dragon_slayer_bonus) {
            damage = limits.IsClassic() ? static_cast<i16>(damage * 2) : SatMul(damage, 2);
        }
    }

    constexpr u16 kBypassMask = kStatusParalyzed | kStatusConfused | kStatusSleeping;
    if ((req.target_status & kBypassMask) != 0u) {
        if ((req.target_status & kStatusSleeping) != 0u) {
            out.cured_statuses |= kStatusSleeping;
            if (damage == 0) damage = 1;
        }
        if ((req.target_status & kStatusConfused) != 0u) {
            out.cured_statuses |= kStatusConfused;
            if (damage == 0) damage = 1;
        }
        if ((req.target_status & kStatusParalyzed) != 0u && damage == 0) {
            damage = 1;
        }
    } else if (!req.is_critical) {
        if (req.target_is_player) {
            bool missed = false;
            if ((req.attacker_status & kStatusBlind) != 0u && rng.Mask(2) != 0) {
                missed = true;
            } else if (!(req.target_evasion < rng.Percent())) {
                missed = true;
            }
            if (missed) {
                out.hit_landed = false;
                damage = 0;
            }
        } else {
            bool missed = false;
            if ((req.attacker_status & kStatusBlind) != 0u && rng.Mask(2) != 0) {
                missed = true;
            } else if (req.attacker_is_player && req.attacker_always_hits) {
                missed = false;
            } else if (req.target_enemy_evade_flag && rng.Mask(2) != 0) {
                missed = true;
            } else if (req.attacker_is_player) {
                if (!(rng.Percent() < req.attacker_accuracy)) {
                    missed = true;
                }
            }
            if (missed) {
                out.hit_landed = false;
                damage = 0;
            }
        }
    }

    if (req.target_defending) {
        const i64 pct = kGuardSpreadPercents[static_cast<usize>(rng.Mod(8))];
        damage = limits.IsClassic() ? static_cast<i16>((static_cast<i32>(damage) * static_cast<i32>(pct)) / 100)
                                    : (SatMul(damage, pct) / kPercentFull);
    }

    if (req.is_critical) {
        const i64 crit_base = RollBaseDamageInternal(req, power, true, rng, limits);
        if (limits.IsClassic()) {
            damage = static_cast<i16>(static_cast<i32>(damage) * 2 + static_cast<i16>(crit_base) / 4);
        } else {
            damage = SatAdd(SatMul(damage, 2), crit_base / 4);
        }
    }

    if (req.target_is_player && req.party_formation == 2u) {
        damage -= (damage >> 2);
    }
    if ((req.target_status & kStatusPoisoned) != 0u) {
        damage -= (damage >> 2);
    }
    if ((req.target_status & (kStatusConfused | kStatusSleeping)) != 0u && damage == 0) {
        damage = 1;
    }
    if (req.is_critical && damage == 0) {
        damage = 1;
    }
    if (req.target_immune) {
        damage = 0;
    }

    if (limits.IsClassic()) {
        const i64 cap = limits.max_damage > 0 ? limits.max_damage : RuleLimits::Classic1to1().max_damage;
        damage = std::clamp<i64>(damage, -cap, cap);
        damage = std::clamp<i64>(damage, -32767, 32767);
    } else if (limits.max_damage > 0) {
        damage = std::clamp<i64>(damage, -limits.max_damage, limits.max_damage);
    }

    out.damage = damage;
    return out;
}

i64 ComputeMagicDamage(const MagicDamageRequest& req, DeterministicRng& rng, const RuleLimits& limits) noexcept {
    i64 damage = 0;
    if (limits.IsClassic()) {
        const u32 rate_scale = static_cast<u32>(req.caster_intelligence);
        const i32 scale = static_cast<i32>((rate_scale + 100u) * 100u);
        damage = static_cast<i32>((static_cast<u32>(req.base_power) * static_cast<u32>(scale)) / 100u);

        const u32 rate_var = static_cast<u32>(req.target_intelligence);
        i32 mult = static_cast<i32>(100 - static_cast<i32>(rate_var / 5u));
        if (mult < 50) mult = 50;
        damage = static_cast<i32>(static_cast<u32>(static_cast<i32>(damage) * mult) / 100u);

        const u16 rule_mask = req.element_mask & kElemAllMask;
        if (rule_mask != 0u) {
            const i16 mod = req.use_special_element_table
                                ? GetSpecialElementDamageRate(req.target_resistances, rule_mask)
                                : SumElementDamageMultiplier(req.target_resistances, rule_mask);
            damage = (static_cast<i32>(damage) * mod) / 100;
        }

        const usize roll = static_cast<usize>(rng.Mask(7));
        damage = (static_cast<i32>(damage) * kMagicDamageVariance[roll]) / 10000;
        if (req.target_is_player && req.party_formation == 2u && damage > 0) {
            damage -= (damage >> 2);
        }
        if (req.target_damage_halved) damage /= 2;
        if (req.target_immune) damage = 0;
        return std::clamp<i64>(damage, -32767, 32767);
    }

    const i64 scale = SatMul(SatAdd(req.caster_intelligence, 100), 100);
    damage = SatMul(req.base_power, scale) / 100;
    const i64 mult = std::max<i64>(50, 100 - (req.target_intelligence / 5));
    damage = SatMul(damage, mult) / 100;
    const u16 rule_mask = req.element_mask & kElemAllMask;
    if (rule_mask != 0u) {
        const i64 mod = req.use_special_element_table ? GetSpecialElementDamageRate(req.target_resistances, rule_mask)
                                                      : SumElementDamageMultiplier(req.target_resistances, rule_mask);
        damage = SatMul(damage, mod) / 100;
    }
    const usize roll = static_cast<usize>(rng.Mask(7));
    damage = SatMul(damage, kMagicDamageVariance[roll]) / 10000;
    if (req.target_is_player && req.party_formation == 2u && damage > 0) {
        damage -= (damage >> 2);
    }
    if (req.target_damage_halved) damage /= 2;
    if (req.target_immune) damage = 0;
    if (limits.max_damage > 0) damage = std::clamp<i64>(damage, -limits.max_damage, limits.max_damage);
    return damage;
}

i64 ComputeBreathDamage(const BreathDamageRequest& req, DeterministicRng& rng, const RuleLimits& limits) noexcept {
    i64 mod = 100;
    if ((req.element_mask & kElemFiveMask) != 0u) {
        mod = SumElementDamageMultiplier(req.target_resistances, req.element_mask & kElemAllMask);
    }
    const i64 variance = kMagicDamageVariance[static_cast<usize>(rng.Mask(7))];
    if (req.target_immune) return 0;
    const i64 quotient = req.divisor != 0 ? (req.caster_hp / req.divisor) : 0;
    if (limits.IsClassic()) {
        const i32 dmg =
            static_cast<i32>((static_cast<i32>(quotient) * static_cast<i32>(variance) * static_cast<i32>(mod)) / 10000);
        return std::clamp<i64>(dmg, 0, 32767);
    }
    i64 dmg = SatMul(SatMul(quotient, variance), mod) / 10000;
    if (dmg < 0) dmg = 0;
    if (limits.max_damage > 0 && dmg > limits.max_damage) dmg = limits.max_damage;
    return dmg;
}

i64 ComputeHealDelta(const HealRequest& req, const RuleLimits& limits) noexcept {
    const usize res = std::min<usize>(req.target_holy_resistance, kResistanceRankCount - 1u);
    if (limits.IsClassic()) {
        const u32 rate = static_cast<u32>(req.caster_intelligence) + 100u;
        const i32 scale = static_cast<i32>(rate * 100u);
        i32 damage = static_cast<i32>((static_cast<u32>(req.ability_power) * static_cast<u32>(scale)) / 100u);
        damage = (damage * kHealRates[res]) / 10000;
        return static_cast<i16>(-damage);
    }
    const i64 scale = SatMul(SatAdd(req.caster_intelligence, 100), 100);
    const i64 base = SatMul(req.ability_power, scale) / 100;
    const i64 amount = SatMul(base, kHealRates[res]) / 10000;
    return -amount;
}

bool RollCriticalHit(i64 critical_chance, DeterministicRng& rng) noexcept {
    return rng.Percent() < critical_chance;
}

bool RollReprisal(i64 reprisal_chance, bool forced_reprisal, DeterministicRng& rng) noexcept {
    if (forced_reprisal) return true;
    return rng.Percent() < reprisal_chance;
}

bool RollStatusResisted(const StatusInflictionRequest& req, DeterministicRng& rng) noexcept {
    i64 threshold = (req.caster_intelligence / 5) + kStatusHitThresholdBase;
    if (threshold > kStatusHitThresholdMax) threshold = kStatusHitThresholdMax;
    i64 rate = kStatusHitRateBase - (req.target_intelligence / 5);
    if (rate < kStatusHitRateMin) rate = kStatusHitRateMin;
    const i16 elem_rate = GetElementHitRate(req.target_resistances, req.element_mask & kElemAllMask);
    if (elem_rate == -1) return false;
    const i64 hit_pct = (threshold * rate * elem_rate) / 10000;
    return rng.Percent() >= hit_pct;
}

BattlerBaseStats RescaleBattlerStats(const StatRescaleRequest& req, const RuleLimits& limits) noexcept {
    BattlerBaseStats out = req.base;
    out.power = ScaleStatValue(req.base.power, static_cast<i64>(req.stat_multipliers[0u]) * 2 + 100, limits);
    out.defense = ScaleStatValue(req.base.defense, static_cast<i64>(req.stat_multipliers[1u]) * 2 + 100, limits);
    out.agility = ScaleStatValue(req.base.agility, static_cast<i64>(req.stat_multipliers[2u]) * 2 + 100, limits);
    out.intelligence =
        ScaleStatValue(req.base.intelligence, static_cast<i64>(req.stat_multipliers[3u]) * 2 + 100, limits);
    out.reprisal_chance =
        ScaleRateValue(req.base.reprisal_chance, static_cast<i64>(req.stat_multipliers[4u]) * 2 + 100);
    out.critical_chance =
        ScaleRateValue(req.base.critical_chance, static_cast<i64>(req.stat_multipliers[5u]) * 2 + 100);
    out.evasion = ScaleRateValue(req.base.evasion, static_cast<i64>(req.stat_multipliers[6u]) * 2 + 100);
    out.accuracy = ScaleRateValue(req.base.accuracy, static_cast<i64>(req.stat_multipliers[7u]) * 2 + 100);

    if (req.is_player) {
        if (req.dragon_form_queued) {
            out.power = limits.IsClassic() ? static_cast<u16>(out.power * 3) : SatMul(out.power, 3);
        }
        if (req.charging) {
            out.power = limits.IsClassic() ? static_cast<u16>(out.power * 3) : SatMul(out.power, 3);
        }
        if (req.selection_bonus) {
            out.power = limits.IsClassic() ? static_cast<u16>(out.power + out.defense) : SatAdd(out.power, out.defense);
            out.defense = 0;
        }
        if (req.is_dragon_form && req.dragon_form_id == kDragonFormEvadeCritBonus) {
            out.evasion = ScaleRateValue(out.evasion + 30, 100);
            out.critical_chance = ScaleRateValue(out.critical_chance + 30, 100);
        }
        if (req.zero_holy_resist) out.resistances[5u] = 0u;
        if (req.zero_fire_resist) out.resistances[0u] = 0u;
        out.power = ScaleStatValue(out.power, 100, limits);
        out.defense = ScaleStatValue(out.defense, 100, limits);
    } else {
        if (req.charging) {
            out.power = limits.IsClassic() ? static_cast<u16>(out.power * 3) : SatMul(out.power, 3);
        }
        if (req.selection_bonus) {
            out.power = limits.IsClassic() ? static_cast<u16>(out.power + out.defense) : SatAdd(out.power, out.defense);
            out.defense = 0;
        }
        out.power = ScaleStatValue(out.power, 100, limits);
        out.defense = ScaleStatValue(out.defense, 100, limits);
        if (req.zero_holy_resist) out.resistances[5u] = 0u;
        if (req.zero_fire_resist) out.resistances[0u] = 0u;
    }
    return out;
}

ExTurnThresholds ComputeExTurnThresholds(Span<const i64> opponent_agilities, const RuleLimits& limits) noexcept {
    if (opponent_agilities.empty()) return {};
    if (limits.IsClassic()) {
        u16 total = 0u;
        u16 maximum = 0u;
        for (const i64 agi : opponent_agilities) {
            const auto v = static_cast<u16>(agi);
            total = static_cast<u16>(total + v);
            if (v > maximum) maximum = v;
        }
        if (total != 0u) {
            total = static_cast<u16>(static_cast<u32>(total) / static_cast<u32>(opponent_agilities.size()));
        }
        return ExTurnThresholds{.average = total, .maximum = maximum};
    }
    i64 total = 0;
    i64 maximum = 0;
    for (const i64 agi : opponent_agilities) {
        total = SatAdd(total, agi);
        if (agi > maximum) maximum = agi;
    }
    return ExTurnThresholds{
        .average = total / static_cast<i64>(opponent_agilities.size()),
        .maximum = maximum,
    };
}

bool QualifiesForExTurn(i64 agility, ExTurnThresholds thresholds, const RuleLimits& limits) noexcept {
    if (limits.IsClassic()) {
        const i32 avg = static_cast<i32>(thresholds.average & 0xFFFF);
        const i32 mx = static_cast<i32>(thresholds.maximum & 0xFFFF);
        return (avg << 1) <= agility && agility >= mx;
    }
    return SatMul(thresholds.average, 2) <= agility && agility >= thresholds.maximum;
}

u8 FindLevelThreshold(i64 level, bool is_player) noexcept {
    const auto& row = kLevelThresholds[is_player ? 1u : 0u];
    const auto lv = static_cast<u8>(std::clamp<i64>(level, 0, 255));
    for (u8 i = 0u; i < row.size(); ++i) {
        if (lv < row[i]) return i;
    }
    return static_cast<u8>(row.size() - 1u);
}

i64 ComputeTurnSpeed(const TurnSpeedEntry& entry, DeterministicRng& rng, const RuleLimits& limits) noexcept {
    if (entry.is_player) {
        i64 prio = 0;
        if (entry.command_type == kCommandAbility) {
            if (entry.ability_type == 0u)
                prio = 4;
            else if (entry.ability_type == 1u || entry.ability_type == 3u)
                prio = 2;
        } else if (entry.command_type == kCommandItem) {
            prio = 1;
        }
        const u8 rank = FindLevelThreshold(entry.level, true);
        const i64 mult = kTurnPriorityMultipliers[rank];
        if (limits.IsClassic()) {
            const auto scaled = static_cast<i16>(static_cast<i32>(prio) * static_cast<i32>(mult));
            return static_cast<i16>(static_cast<i32>(scaled) / 100 + static_cast<i32>(entry.agility));
        }
        return SatAdd(SatMul(prio, mult) / 100, entry.agility);
    }
    const u8 enemy_rank = std::min<u8>(FindLevelThreshold(entry.level, false), 3u);
    const i8 roll = kEnemyAgilityRolls[enemy_rank][static_cast<usize>(rng.Mask(0xF))];
    if (limits.IsClassic()) {
        return static_cast<i16>(static_cast<i32>(entry.agility) + roll);
    }
    return SatAdd(entry.agility, roll);
}

void SortTurnOrder(std::span<TurnOrderRank> ranks, const RuleLimits& limits) noexcept {
    if (ranks.size() < 2u) return;
    if (limits.IsClassic()) {
        for (usize i = 0u; i + 1u < ranks.size(); ++i) {
            for (usize j = i + 1u; j < ranks.size(); ++j) {
                if (ranks[i].speed < ranks[j].speed) {
                    const TurnOrderRank held = ranks[i];
                    ranks[i] = ranks[j];
                    ranks[j] = held;
                }
            }
        }
        return;
    }
    std::ranges::stable_sort(ranks,
                             [](const TurnOrderRank& a, const TurnOrderRank& b) noexcept { return a.speed > b.speed; });
}

i64 ComputePoisonDamage(i64 current_hp) noexcept {
    if (current_hp <= 0) return 0;
    return SatAdd(current_hp, 5) / 10;
}

bool RollStatusRecovery(u8 turn_counter, u8 status_resistance, DeterministicRng& rng) noexcept {
    if (turn_counter == 0u) return false;
    const i32 r100 = rng.Percent();
    if (turn_counter < 3u ? (kStatusRecoveryChances[turn_counter] >= r100) : (r100 < 76)) {
        return true;
    }
    const u8 penalty = kStatusRecoveryPenalties[std::min<usize>(status_resistance, kResistanceRankCount - 1u)];
    const i32 limit = 10000 - static_cast<i32>(penalty) * 50;
    return rng.Mod(10000) <= limit;
}

StatusTickResult TickStatusCounters(const StatusTickInput& input) noexcept {
    StatusTickResult out{
        .charge_counter = input.charge_counter,
        .status_counter = input.status_counter,
    };
    if (input.is_player) {
        if (input.dragon_form_queued && out.charge_counter < 6u) ++out.charge_counter;
        if (input.has_egg && out.status_counter < 6u) ++out.status_counter;
        if (input.charging && out.charge_counter < 3u) ++out.charge_counter;
        if (input.has_egg && out.status_counter == 5u) out.egg_hatched = true;
    } else {
        if (input.charging && out.charge_counter < 3u) ++out.charge_counter;
    }
    if (input.charging && out.charge_counter == 3u) out.charge_expired = true;
    return out;
}

i64 ComputeTurnRegenHpDelta(const TurnRegenInput& input) noexcept {
    if (!input.is_player) {
        return (input.status & kStatusRegenHalf) != 0u ? -(input.max_hp >> 1) : 0;
    }
    i64 delta = 0;
    if (input.party_formation == 5u) delta -= 1;
    if (input.is_peco) delta -= SatAdd(input.max_hp, 10) / 20;
    if (input.is_healing_dragon_form) delta -= SatAdd(input.max_hp, 10) / 20;
    if (input.has_beast_spear) {
        delta = SatAdd(delta, SatAdd(input.max_hp, 10) / 20);
        if (delta >= input.current_hp) delta = input.current_hp - 1;
    }
    if (input.has_life_armor) delta -= 1;
    delta -= static_cast<i64>(input.regen_accessory_count);
    if ((input.status & kStatusRegenHalf) != 0u) delta -= (input.max_hp >> 1);
    return delta;
}

u8 ComputeEscapeChance(i64 agility_diff, u8 attempt, bool party_low_hp) noexcept {
    constexpr std::array<u8, 6u> kBaseThresholds{{32u, 36u, 40u, 44u, 48u, 52u}};
    const i64 bucket = (agility_diff + 32) / 16;
    u32 chance = 0u;
    if (bucket < 0) {
        chance = 28u;
    } else if (bucket >= 6) {
        chance = 56u;
    } else {
        chance = kBaseThresholds[static_cast<usize>(bucket)];
    }
    if (attempt == 2u) chance += 8u;
    if (party_low_hp) chance += 8u;
    return static_cast<u8>(std::min<u32>(chance, 64u));
}

} // namespace bof3::sim_rules
