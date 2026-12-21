#pragma once

#include <bof3/types.hpp>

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
[[nodiscard]] constexpr i32 wrap32(u32 value) noexcept {
    return static_cast<i32>(value);
}

[[nodiscard]] constexpr i32 mul32(i32 left, i32 right) noexcept {
    return wrap32(static_cast<u32>(left) * static_cast<u32>(right));
}

[[nodiscard]] constexpr i32 shl32(i32 value, u32 shift) noexcept {
    return wrap32(static_cast<u32>(value) << shift);
}

[[nodiscard]] constexpr i16 truncate16(i32 value) noexcept {
    return static_cast<i16>(static_cast<u16>(value));
}
} // namespace detail

[[nodiscard]] constexpr i32 battle_scale_damage(const BattleScaleDamageInput& in) noexcept {
    i32 damage = detail::shl32(in.damage, 8);
    i32 value = (0x100 - detail::shl32(damage / 0x3E800, 17)) >> 8;
    value = std::max(value, 0xCD);
    damage = detail::mul32(damage, value) >> 8;
    damage = detail::mul32(damage, in.multiplier) >> 8;
    if ((in.elements & kBattleElementMask) != 0u) {
        damage = detail::mul32(damage, in.element_modifier) / 100;
    }
    if ((in.elements & kBattleElementHoly) != 0u) {
        damage = detail::mul32(damage, in.holy_rate) / 100;
    }
    if ((static_cast<u32>(damage) & 0xFFu) >= 0x80u) damage = detail::wrap32(static_cast<u32>(damage) + 256u);
    return detail::shl32(damage, 8) >> 16;
}

[[nodiscard]] constexpr i32 battle_base_damage(const BattleBaseDamageInput& in) noexcept {
    i32 damage =
        in.skip_reduction ? in.power : detail::wrap32(static_cast<u32>(in.power) - static_cast<u32>(in.defense));
    damage = std::max(damage, 0);
    return detail::wrap32(static_cast<u32>(damage) + static_cast<u32>(in.random_low));
}

[[nodiscard]] constexpr i32 battle_party_base_damage(const BattlePartyBaseDamageInput& in) noexcept {
    i32 damage =
        in.skip_reduction ? in.power : detail::wrap32(static_cast<u32>(in.power) - (in.party_defense & 0xFFFFu));
    damage = std::max(damage, 0);
    // The provider clamps negative damage before selecting a band. Every
    // reachable result uses the first divisor, even on a zero-damage hit.
    const i32 divisor = in.band_divisors.empty() || !in.band_divisors.front() ? 10 : in.band_divisors.front();
    damage = detail::shl32(damage, 8);
    const i32 level = detail::shl32(in.attacker_level, 8);
    const i32 style = detail::shl32(detail::wrap32(static_cast<u32>(in.random_style) + 2u), 8);
    const i32 denominator = detail::shl32(divisor, 8);
    damage = detail::wrap32(static_cast<u32>(damage) + static_cast<u32>(detail::mul32(level, style) / denominator));
    damage >>= 8;
    return detail::wrap32(static_cast<u32>(damage) + static_cast<u32>(in.random_low));
}

[[nodiscard]] constexpr bool battle_party_hit_lands(const BattleHitInput& in) noexcept {
    return in.threshold < in.percent_roll;
}

[[nodiscard]] constexpr bool battle_enemy_hit_lands(const BattleHitInput& in) noexcept {
    return in.percent_roll < in.threshold;
}

[[nodiscard]] constexpr bool battle_evade_roll(u32 roll) noexcept {
    return roll != 0u;
}

[[nodiscard]] constexpr i32 battle_family_damage(const BattleFamilyDamageInput& in) noexcept {
    i32 damage = in.damage;
    if (in.demon_weapon && in.demon_target) damage = detail::truncate16(detail::mul32(damage, 2));
    if (in.dragon_weapon && in.dragon_target) damage = detail::truncate16(detail::mul32(damage, 2));
    return damage;
}

[[nodiscard]] constexpr bool battle_status_blocks_hit(u16 status) noexcept {
    return (status & (kBattleStatusParalyzed | kBattleStatusConfused | kBattleStatusSleeping)) != 0u;
}

[[nodiscard]] constexpr i32 battle_status_blocked_damage(const BattleStatusDamageInput& in) noexcept {
    if (in.damage == 0 && (in.status & (kBattleStatusParalyzed | kBattleStatusConfused | kBattleStatusSleeping)) != 0u)
        return 1;
    return in.damage;
}

[[nodiscard]] constexpr i32 battle_status_minimum_damage(const BattleStatusDamageInput& in) noexcept {
    if (in.damage == 0 && (in.status & (kBattleStatusConfused | kBattleStatusSleeping)) != 0u) return 1;
    return in.damage;
}

[[nodiscard]] constexpr i32 battle_spread_damage(const BattleSpreadInput& in) noexcept {
    return detail::mul32(in.damage, in.percent) / 100;
}

[[nodiscard]] constexpr i32 battle_critical_damage(const BattleCriticalInput& in) noexcept {
    return detail::wrap32(static_cast<u32>(in.damage) * 2u + static_cast<u32>(in.bonus));
}

[[nodiscard]] constexpr i32 battle_formation_damage(i32 damage) noexcept {
    return damage - (damage >> 2);
}

[[nodiscard]] constexpr i32 battle_poison_reduction(i32 damage) noexcept {
    return damage - (damage >> 2);
}

[[nodiscard]] constexpr i32 battle_immune_damage(const BattleImmuneInput& in) noexcept {
    return in.immune ? 0 : in.damage;
}

[[nodiscard]] constexpr i32 battle_critical_minimum_damage(const BattleMinimumDamageInput& in) noexcept {
    return in.raises && in.damage == 0 ? 1 : in.damage;
}

// Replaceable damage rules. Every input is explicit so a world can swap one
// choice without sharing mutable combat state.
struct BattleDamage {
    decltype(&battle_scale_damage) scale_damage{battle_scale_damage};
    decltype(&battle_base_damage) base_damage{battle_base_damage};
    decltype(&battle_party_base_damage) party_base_damage{battle_party_base_damage};
    decltype(&battle_party_hit_lands) party_hit_lands{battle_party_hit_lands};
    decltype(&battle_enemy_hit_lands) enemy_hit_lands{battle_enemy_hit_lands};
    decltype(&battle_evade_roll) evade_roll{battle_evade_roll};
    decltype(&battle_family_damage) family_damage{battle_family_damage};
    decltype(&battle_status_blocks_hit) status_blocks_hit{battle_status_blocks_hit};
    decltype(&battle_status_blocked_damage) status_blocked_damage{battle_status_blocked_damage};
    decltype(&battle_status_minimum_damage) status_minimum_damage{battle_status_minimum_damage};
    decltype(&battle_spread_damage) spread_damage{battle_spread_damage};
    decltype(&battle_critical_damage) critical_damage{battle_critical_damage};
    decltype(&battle_formation_damage) formation_damage{battle_formation_damage};
    decltype(&battle_poison_reduction) poison_reduction{battle_poison_reduction};
    decltype(&battle_immune_damage) immune_damage{battle_immune_damage};
    decltype(&battle_critical_minimum_damage) critical_minimum_damage{battle_critical_minimum_damage};

    [[nodiscard]] bool valid() const noexcept {
        return scale_damage && base_damage && party_base_damage && party_hit_lands && enemy_hit_lands && evade_roll &&
               family_damage && status_blocks_hit && status_blocked_damage && status_minimum_damage && spread_damage &&
               critical_damage && formation_damage && poison_reduction && immune_damage && critical_minimum_damage;
    }
};

} // namespace bof3
