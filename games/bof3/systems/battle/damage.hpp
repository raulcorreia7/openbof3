#pragma once

#include <bof3/assets/schema/types.hpp>

#include <algorithm>
#include <span>

namespace bof3 {

inline constexpr u16 kBattleStatusRegenHalf = 1u << 0;
inline constexpr u16 kBattleStatusParalyzed = 1u << 2;
inline constexpr u16 kBattleStatusBlind = 1u << 3;
inline constexpr u16 kBattleStatusSilenced = 1u << 4;
inline constexpr u16 kBattleStatusConfused = 1u << 5;
inline constexpr u16 kBattleStatusSleeping = 1u << 6;
inline constexpr u16 kBattleStatusPoisoned = 1u << 7;
inline constexpr u16 kBattleStatusPetrified = 1u << 8;
inline constexpr u16 kBattleStatusEgg = 1u << 11;
inline constexpr u16 kBattleStatusKo = 1u << 14;
inline constexpr u16 kBattleElementFire = 1u << 0;
inline constexpr u16 kBattleElementFrost = 1u << 1;
inline constexpr u16 kBattleElementElectric = 1u << 2;
inline constexpr u16 kBattleElementEarth = 1u << 3;
inline constexpr u16 kBattleElementWind = 1u << 4;
inline constexpr u16 kBattleElementHoly = 1u << 5;
inline constexpr u16 kBattleElementMask =
    kBattleElementFire | kBattleElementFrost | kBattleElementElectric | kBattleElementEarth | kBattleElementWind;

namespace internal::damage {
inline constexpr u32 kFixedShift = 8u;
inline constexpr u32 kRoundShift = 16u;
inline constexpr u32 kScaleSlopeShift = 17u;
inline constexpr i32 kFixedOne = 0x100;
inline constexpr u32 kFixedOneU = 256u;
inline constexpr i32 kScaleDenominator = 0x3E800;
inline constexpr i32 kScaleMinFactor = 0xCD;
inline constexpr i32 kPercentDivisor = 100;
inline constexpr u32 kFractionByteMask = 0xFFu;
inline constexpr u32 kHalfFractionByte = 0x80u;
inline constexpr u32 kPartyDefenseMask = 0xFFFFu;
inline constexpr i32 kDefaultBandDivisor = 10;
} // namespace internal::damage

struct BattleScaleDamageInput {
    i32 damage{};
    i32 multiplier{};
    u16 elements{};
    i32 element_modifier{};
    i32 holy_rate{};
};

struct BattleBaseDamageInput {
    i32 power{};
    i32 defense{};
    bool skip_reduction{};
    i32 random_low{};
};

struct BattlePartyBaseDamageInput {
    i32 power{};
    i32 defense{};
    u32 party_defense{};
    bool skip_reduction{};
    i32 attacker_level{};
    std::span<const u8> band_divisors{};
    i32 random_style{};
    i32 random_low{};
    bool fix_enemy_chip_band{};
};

struct BattleHitInput {
    i32 threshold{};
    i32 percent_roll{};
};

struct BattleFamilyDamageInput {
    i32 damage{};
    bool demon_weapon{};
    bool demon_target{};
    bool dragon_weapon{};
    bool dragon_target{};
};

struct BattleStatusDamageInput {
    i32 damage{};
    u16 status{};
};

struct BattleSpreadInput {
    i32 damage{};
    i32 percent{};
};

struct BattleCriticalInput {
    i32 damage{};
    i32 bonus{};
};

struct BattleImmuneInput {
    i32 damage{};
    bool immune{};
};

struct BattleMinimumDamageInput {
    i32 damage{};
    bool raises{};
};

namespace internal {
[[nodiscard]] constexpr i32 Wrap32(u32 value) noexcept {
    return static_cast<i32>(value);
}

[[nodiscard]] constexpr i32 Mul32(i32 left, i32 right) noexcept {
    return Wrap32(static_cast<u32>(left) * static_cast<u32>(right));
}

[[nodiscard]] constexpr i32 Shl32(i32 value, u32 shift) noexcept {
    return Wrap32(static_cast<u32>(value) << shift);
}

[[nodiscard]] constexpr i16 Truncate16(i32 value) noexcept {
    return static_cast<i16>(static_cast<u16>(value));
}
} // namespace internal

[[nodiscard]] constexpr i32 BattleScaleDamage(const BattleScaleDamageInput& in) noexcept {
    i32 damage = internal::Shl32(in.damage, internal::damage::kFixedShift);
    i32 value = (internal::damage::kFixedOne -
                 internal::Shl32(damage / internal::damage::kScaleDenominator, internal::damage::kScaleSlopeShift)) >>
                internal::damage::kFixedShift;
    value = std::max(value, internal::damage::kScaleMinFactor);
    damage = internal::Mul32(damage, value) >> internal::damage::kFixedShift;
    damage = internal::Mul32(damage, in.multiplier) >> internal::damage::kFixedShift;
    if ((in.elements & kBattleElementMask) != 0u) {
        damage = internal::Mul32(damage, in.element_modifier) / internal::damage::kPercentDivisor;
    }
    if ((in.elements & kBattleElementHoly) != 0u) {
        damage = internal::Mul32(damage, in.holy_rate) / internal::damage::kPercentDivisor;
    }
    if ((static_cast<u32>(damage) & internal::damage::kFractionByteMask) >= internal::damage::kHalfFractionByte)
        damage = internal::Wrap32(static_cast<u32>(damage) + internal::damage::kFixedOneU);
    return internal::Shl32(damage, internal::damage::kFixedShift) >> internal::damage::kRoundShift;
}

[[nodiscard]] constexpr i32 BattleBaseDamage(const BattleBaseDamageInput& in) noexcept {
    i32 damage =
        in.skip_reduction ? in.power : internal::Wrap32(static_cast<u32>(in.power) - static_cast<u32>(in.defense));
    damage = std::max(damage, 0);
    return internal::Wrap32(static_cast<u32>(damage) + static_cast<u32>(in.random_low));
}

[[nodiscard]] constexpr i32 BattlePartyBaseDamage(const BattlePartyBaseDamageInput& in) noexcept {
    constexpr i32 kChipBandStep = -5;
    constexpr i32 kChipBandZeroFloor = -4;
    constexpr i32 kChipBandMaxThreshold = -0x33;
    constexpr i32 kChipBandMax = 8;

    i32 damage =
        in.skip_reduction
            ? in.power
            : internal::Wrap32(static_cast<u32>(in.power) - (in.party_defense & internal::damage::kPartyDefenseMask));
    i32 band = 0;
    if (in.fix_enemy_chip_band) {
        band = damage / kChipBandStep;
        if (damage >= kChipBandZeroFloor) band = 0;
        if (damage < kChipBandMaxThreshold) band = kChipBandMax;
        if (damage < 0) damage = 0;
    } else {
        // Retail clamps negative damage before band selection, so every reachable hit uses band 0.
        if (damage < 0) damage = 0;
        band = 0;
    }
    const usize band_idx = static_cast<usize>(std::clamp(band, 0, kChipBandMax));
    const i32 divisor = (band_idx < in.band_divisors.size() && in.band_divisors[band_idx] != 0u)
                            ? static_cast<i32>(in.band_divisors[band_idx])
                            : internal::damage::kDefaultBandDivisor;
    damage = internal::Shl32(damage, internal::damage::kFixedShift);
    const i32 level = internal::Shl32(in.attacker_level, internal::damage::kFixedShift);
    const i32 style =
        internal::Shl32(internal::Wrap32(static_cast<u32>(in.random_style) + 2u), internal::damage::kFixedShift);
    const i32 denominator = internal::Shl32(divisor, internal::damage::kFixedShift);
    damage = internal::Wrap32(static_cast<u32>(damage) + static_cast<u32>(internal::Mul32(level, style) / denominator));
    damage >>= internal::damage::kFixedShift;
    return internal::Wrap32(static_cast<u32>(damage) + static_cast<u32>(in.random_low));
}

[[nodiscard]] constexpr bool BattlePartyHitLands(const BattleHitInput& in) noexcept {
    return in.threshold < in.percent_roll;
}

[[nodiscard]] constexpr bool BattleEnemyHitLands(const BattleHitInput& in) noexcept {
    return in.percent_roll < in.threshold;
}

[[nodiscard]] constexpr bool BattleEvadeRoll(u32 roll) noexcept {
    return roll != 0u;
}

[[nodiscard]] constexpr i32 BattleFamilyDamage(const BattleFamilyDamageInput& in) noexcept {
    i32 damage = in.damage;
    if (in.demon_weapon && in.demon_target) damage = internal::Truncate16(internal::Mul32(damage, 2));
    if (in.dragon_weapon && in.dragon_target) damage = internal::Truncate16(internal::Mul32(damage, 2));
    return damage;
}

[[nodiscard]] constexpr bool BattleStatusBlocksHit(u16 status) noexcept {
    return (status & (kBattleStatusParalyzed | kBattleStatusConfused | kBattleStatusSleeping)) != 0u;
}

[[nodiscard]] constexpr i32 BattleStatusBlockedDamage(const BattleStatusDamageInput& in) noexcept {
    if (in.damage == 0 && (in.status & (kBattleStatusParalyzed | kBattleStatusConfused | kBattleStatusSleeping)) != 0u)
        return 1;
    return in.damage;
}

[[nodiscard]] constexpr i32 BattleStatusMinimumDamage(const BattleStatusDamageInput& in) noexcept {
    if (in.damage == 0 && (in.status & (kBattleStatusConfused | kBattleStatusSleeping)) != 0u) return 1;
    return in.damage;
}

[[nodiscard]] constexpr i32 BattleSpreadDamage(const BattleSpreadInput& in) noexcept {
    return internal::Mul32(in.damage, in.percent) / internal::damage::kPercentDivisor;
}

[[nodiscard]] constexpr i32 BattleCriticalDamage(const BattleCriticalInput& in) noexcept {
    return internal::Wrap32(static_cast<u32>(in.damage) * 2u + static_cast<u32>(in.bonus));
}

[[nodiscard]] constexpr i32 BattleFormationDamage(i32 damage) noexcept {
    return damage - (damage >> 2);
}

[[nodiscard]] constexpr i32 BattlePoisonReduction(i32 damage) noexcept {
    return damage - (damage >> 2);
}

[[nodiscard]] constexpr i32 BattleImmuneDamage(const BattleImmuneInput& in) noexcept {
    return in.immune ? 0 : in.damage;
}

[[nodiscard]] constexpr i32 BattleCriticalMinimumDamage(const BattleMinimumDamageInput& in) noexcept {
    return in.raises && in.damage == 0 ? 1 : in.damage;
}

// Replaceable damage rules. Every input is explicit so a world can swap one
// choice without sharing mutable combat state.
struct BattleDamage {
    decltype(&BattleScaleDamage) scale_damage{BattleScaleDamage};
    decltype(&BattleBaseDamage) base_damage{BattleBaseDamage};
    decltype(&BattlePartyBaseDamage) party_base_damage{BattlePartyBaseDamage};
    decltype(&BattlePartyHitLands) party_hit_lands{BattlePartyHitLands};
    decltype(&BattleEnemyHitLands) enemy_hit_lands{BattleEnemyHitLands};
    decltype(&BattleEvadeRoll) evade_roll{BattleEvadeRoll};
    decltype(&BattleFamilyDamage) family_damage{BattleFamilyDamage};
    decltype(&BattleStatusBlocksHit) status_blocks_hit{BattleStatusBlocksHit};
    decltype(&BattleStatusBlockedDamage) status_blocked_damage{BattleStatusBlockedDamage};
    decltype(&BattleStatusMinimumDamage) status_minimum_damage{BattleStatusMinimumDamage};
    decltype(&BattleSpreadDamage) spread_damage{BattleSpreadDamage};
    decltype(&BattleCriticalDamage) critical_damage{BattleCriticalDamage};
    decltype(&BattleFormationDamage) formation_damage{BattleFormationDamage};
    decltype(&BattlePoisonReduction) poison_reduction{BattlePoisonReduction};
    decltype(&BattleImmuneDamage) immune_damage{BattleImmuneDamage};
    decltype(&BattleCriticalMinimumDamage) critical_minimum_damage{BattleCriticalMinimumDamage};

    [[nodiscard]] bool CoreHooksValid() const noexcept {
        return scale_damage && base_damage && party_base_damage && party_hit_lands && enemy_hit_lands && evade_roll &&
               family_damage && status_blocks_hit;
    }

    [[nodiscard]] bool ModifierHooksValid() const noexcept {
        return status_blocked_damage && status_minimum_damage && spread_damage && critical_damage && formation_damage &&
               poison_reduction && immune_damage && critical_minimum_damage;
    }

    [[nodiscard]] bool Valid() const noexcept { return CoreHooksValid() && ModifierHooksValid(); }
};

} // namespace bof3
