#pragma once

#include <bof3/assets/schema/types.hpp>

#include <algorithm>
#include <span>

namespace bof3 {

inline constexpr u16 kBattleStatusParalyzed = 1u << 2;
inline constexpr u16 kBattleStatusBlind = 1u << 3;
inline constexpr u16 kBattleStatusConfused = 1u << 5;
inline constexpr u16 kBattleStatusSleeping = 1u << 6;
inline constexpr u16 kBattleStatusPoisoned = 1u << 7;
inline constexpr u16 kBattleElementFire = 1u << 0;
inline constexpr u16 kBattleElementFrost = 1u << 1;
inline constexpr u16 kBattleElementElectric = 1u << 2;
inline constexpr u16 kBattleElementEarth = 1u << 3;
inline constexpr u16 kBattleElementWind = 1u << 4;
inline constexpr u16 kBattleElementHoly = 1u << 5;
inline constexpr u16 kBattleElementMask =
    kBattleElementFire | kBattleElementFrost | kBattleElementElectric | kBattleElementEarth | kBattleElementWind;

namespace detail::damage {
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
} // namespace detail::damage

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

namespace detail {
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
} // namespace detail

[[nodiscard]] constexpr i32 BattleScaleDamage(const BattleScaleDamageInput& in) noexcept {
    i32 damage = detail::Shl32(in.damage, detail::damage::kFixedShift);
    i32 value = (detail::damage::kFixedOne -
                 detail::Shl32(damage / detail::damage::kScaleDenominator, detail::damage::kScaleSlopeShift)) >>
                detail::damage::kFixedShift;
    value = std::max(value, detail::damage::kScaleMinFactor);
    damage = detail::Mul32(damage, value) >> detail::damage::kFixedShift;
    damage = detail::Mul32(damage, in.multiplier) >> detail::damage::kFixedShift;
    if ((in.elements & kBattleElementMask) != 0u) {
        damage = detail::Mul32(damage, in.element_modifier) / detail::damage::kPercentDivisor;
    }
    if ((in.elements & kBattleElementHoly) != 0u) {
        damage = detail::Mul32(damage, in.holy_rate) / detail::damage::kPercentDivisor;
    }
    if ((static_cast<u32>(damage) & detail::damage::kFractionByteMask) >= detail::damage::kHalfFractionByte)
        damage = detail::Wrap32(static_cast<u32>(damage) + detail::damage::kFixedOneU);
    return detail::Shl32(damage, detail::damage::kFixedShift) >> detail::damage::kRoundShift;
}

[[nodiscard]] constexpr i32 BattleBaseDamage(const BattleBaseDamageInput& in) noexcept {
    i32 damage =
        in.skip_reduction ? in.power : detail::Wrap32(static_cast<u32>(in.power) - static_cast<u32>(in.defense));
    damage = std::max(damage, 0);
    return detail::Wrap32(static_cast<u32>(damage) + static_cast<u32>(in.random_low));
}

[[nodiscard]] constexpr i32 BattlePartyBaseDamage(const BattlePartyBaseDamageInput& in) noexcept {
    i32 damage =
        in.skip_reduction
            ? in.power
            : detail::Wrap32(static_cast<u32>(in.power) - (in.party_defense & detail::damage::kPartyDefenseMask));
    damage = std::max(damage, 0);
    // The provider clamps negative damage before selecting a band. Every
    // reachable result uses the first divisor, even on a zero-damage hit.
    const i32 divisor = in.band_divisors.empty() || !in.band_divisors.front() ? detail::damage::kDefaultBandDivisor
                                                                              : in.band_divisors.front();
    damage = detail::Shl32(damage, detail::damage::kFixedShift);
    const i32 level = detail::Shl32(in.attacker_level, detail::damage::kFixedShift);
    const i32 style =
        detail::Shl32(detail::Wrap32(static_cast<u32>(in.random_style) + 2u), detail::damage::kFixedShift);
    const i32 denominator = detail::Shl32(divisor, detail::damage::kFixedShift);
    damage = detail::Wrap32(static_cast<u32>(damage) + static_cast<u32>(detail::Mul32(level, style) / denominator));
    damage >>= detail::damage::kFixedShift;
    return detail::Wrap32(static_cast<u32>(damage) + static_cast<u32>(in.random_low));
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
    if (in.demon_weapon && in.demon_target) damage = detail::Truncate16(detail::Mul32(damage, 2));
    if (in.dragon_weapon && in.dragon_target) damage = detail::Truncate16(detail::Mul32(damage, 2));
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
    return detail::Mul32(in.damage, in.percent) / detail::damage::kPercentDivisor;
}

[[nodiscard]] constexpr i32 BattleCriticalDamage(const BattleCriticalInput& in) noexcept {
    return detail::Wrap32(static_cast<u32>(in.damage) * 2u + static_cast<u32>(in.bonus));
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
