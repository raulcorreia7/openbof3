#pragma once

#include <algorithm>
#include <cstdint>
#include <span>

namespace bof3 {

inline constexpr std::uint16_t kBattleStatusParalyzed = 1u << 2;
inline constexpr std::uint16_t kBattleStatusBlind = 1u << 3;
inline constexpr std::uint16_t kBattleStatusConfused = 1u << 5;
inline constexpr std::uint16_t kBattleStatusSleeping = 1u << 6;
inline constexpr std::uint16_t kBattleStatusPoisoned = 1u << 7;
inline constexpr std::uint16_t kBattleElementFire = 1u << 0;
inline constexpr std::uint16_t kBattleElementFrost = 1u << 1;
inline constexpr std::uint16_t kBattleElementElectric = 1u << 2;
inline constexpr std::uint16_t kBattleElementEarth = 1u << 3;
inline constexpr std::uint16_t kBattleElementWind = 1u << 4;
inline constexpr std::uint16_t kBattleElementHoly = 1u << 5;
inline constexpr std::uint16_t kBattleElementMask =
    kBattleElementFire | kBattleElementFrost | kBattleElementElectric | kBattleElementEarth | kBattleElementWind;

struct BattleScaleDamageInput {
    std::int32_t damage{};
    std::int32_t multiplier{};
    std::uint16_t elements{};
    std::int32_t element_modifier{};
    std::int32_t holy_rate{};
};

struct BattleBaseDamageInput {
    std::int32_t power{};
    std::int32_t defense{};
    bool skip_reduction{};
    std::int32_t random_low{};
};

struct BattlePartyBaseDamageInput {
    std::int32_t power{};
    std::int32_t defense{};
    std::uint32_t party_defense{};
    bool skip_reduction{};
    std::int32_t attacker_level{};
    std::span<const std::uint8_t> band_divisors{};
    std::int32_t random_style{};
    std::int32_t random_low{};
};

struct BattleHitInput {
    std::int32_t threshold{};
    std::int32_t percent_roll{};
};

struct BattleFamilyDamageInput {
    std::int32_t damage{};
    bool demon_weapon{};
    bool demon_target{};
    bool dragon_weapon{};
    bool dragon_target{};
};

struct BattleStatusDamageInput {
    std::int32_t damage{};
    std::uint16_t status{};
};

struct BattleSpreadInput {
    std::int32_t damage{};
    std::int32_t percent{};
};

struct BattleCriticalInput {
    std::int32_t damage{};
    std::int32_t bonus{};
};

struct BattleImmuneInput {
    std::int32_t damage{};
    bool immune{};
};

struct BattleMinimumDamageInput {
    std::int32_t damage{};
    bool raises{};
};

namespace detail {
[[nodiscard]] constexpr std::int32_t wrap32(std::uint32_t value) noexcept {
    return static_cast<std::int32_t>(value);
}

[[nodiscard]] constexpr std::int32_t mul32(std::int32_t left, std::int32_t right) noexcept {
    return wrap32(static_cast<std::uint32_t>(left) * static_cast<std::uint32_t>(right));
}

[[nodiscard]] constexpr std::int32_t shl32(std::int32_t value, unsigned shift) noexcept {
    return wrap32(static_cast<std::uint32_t>(value) << shift);
}

[[nodiscard]] constexpr std::int16_t truncate16(std::int32_t value) noexcept {
    return static_cast<std::int16_t>(static_cast<std::uint16_t>(value));
}
} // namespace detail

[[nodiscard]] constexpr std::int32_t battle_scale_damage(const BattleScaleDamageInput& in) noexcept {
    std::int32_t damage = detail::shl32(in.damage, 8);
    std::int32_t value = (0x100 - detail::shl32(damage / 0x3E800, 17)) >> 8;
    value = std::max(value, 0xCD);
    damage = detail::mul32(damage, value) >> 8;
    damage = detail::mul32(damage, in.multiplier) >> 8;
    if ((in.elements & kBattleElementMask) != 0u) {
        damage = detail::mul32(damage, in.element_modifier) / 100;
    }
    if ((in.elements & kBattleElementHoly) != 0u) {
        damage = detail::mul32(damage, in.holy_rate) / 100;
    }
    if ((static_cast<std::uint32_t>(damage) & 0xFFu) >= 0x80u)
        damage = detail::wrap32(static_cast<std::uint32_t>(damage) + 256u);
    return detail::shl32(damage, 8) >> 16;
}

[[nodiscard]] constexpr std::int32_t battle_base_damage(const BattleBaseDamageInput& in) noexcept {
    std::int32_t damage =
        in.skip_reduction
            ? in.power
            : detail::wrap32(static_cast<std::uint32_t>(in.power) - static_cast<std::uint32_t>(in.defense));
    damage = std::max(damage, 0);
    return detail::wrap32(static_cast<std::uint32_t>(damage) + static_cast<std::uint32_t>(in.random_low));
}

[[nodiscard]] constexpr std::int32_t battle_party_base_damage(const BattlePartyBaseDamageInput& in) noexcept {
    std::int32_t damage = in.skip_reduction
                              ? in.power
                              : detail::wrap32(static_cast<std::uint32_t>(in.power) - (in.party_defense & 0xFFFFu));
    damage = std::max(damage, 0);
    // The provider clamps negative damage before selecting a band. Every
    // reachable result uses the first divisor, even on a zero-damage hit.
    const std::int32_t divisor = in.band_divisors.empty() || !in.band_divisors.front() ? 10 : in.band_divisors.front();
    damage = detail::shl32(damage, 8);
    const std::int32_t level = detail::shl32(in.attacker_level, 8);
    const std::int32_t style = detail::shl32(detail::wrap32(static_cast<std::uint32_t>(in.random_style) + 2u), 8);
    const std::int32_t denominator = detail::shl32(divisor, 8);
    damage = detail::wrap32(static_cast<std::uint32_t>(damage) +
                            static_cast<std::uint32_t>(detail::mul32(level, style) / denominator));
    damage >>= 8;
    return detail::wrap32(static_cast<std::uint32_t>(damage) + static_cast<std::uint32_t>(in.random_low));
}

[[nodiscard]] constexpr bool battle_party_hit_lands(const BattleHitInput& in) noexcept {
    return in.threshold < in.percent_roll;
}

[[nodiscard]] constexpr bool battle_enemy_hit_lands(const BattleHitInput& in) noexcept {
    return in.percent_roll < in.threshold;
}

[[nodiscard]] constexpr bool battle_evade_roll(std::uint32_t roll) noexcept {
    return roll != 0u;
}

[[nodiscard]] constexpr std::int32_t battle_family_damage(const BattleFamilyDamageInput& in) noexcept {
    std::int32_t damage = in.damage;
    if (in.demon_weapon && in.demon_target) damage = detail::truncate16(detail::mul32(damage, 2));
    if (in.dragon_weapon && in.dragon_target) damage = detail::truncate16(detail::mul32(damage, 2));
    return damage;
}

[[nodiscard]] constexpr bool battle_status_blocks_hit(std::uint16_t status) noexcept {
    return (status & (kBattleStatusParalyzed | kBattleStatusConfused | kBattleStatusSleeping)) != 0u;
}

[[nodiscard]] constexpr std::int32_t battle_status_blocked_damage(const BattleStatusDamageInput& in) noexcept {
    if (in.damage == 0 && (in.status & (kBattleStatusParalyzed | kBattleStatusConfused | kBattleStatusSleeping)) != 0u)
        return 1;
    return in.damage;
}

[[nodiscard]] constexpr std::int32_t battle_status_minimum_damage(const BattleStatusDamageInput& in) noexcept {
    if (in.damage == 0 && (in.status & (kBattleStatusConfused | kBattleStatusSleeping)) != 0u) return 1;
    return in.damage;
}

[[nodiscard]] constexpr std::int32_t battle_spread_damage(const BattleSpreadInput& in) noexcept {
    return detail::mul32(in.damage, in.percent) / 100;
}

[[nodiscard]] constexpr std::int32_t battle_critical_damage(const BattleCriticalInput& in) noexcept {
    return detail::wrap32(static_cast<std::uint32_t>(in.damage) * 2u + static_cast<std::uint32_t>(in.bonus));
}

[[nodiscard]] constexpr std::int32_t battle_formation_damage(std::int32_t damage) noexcept {
    return damage - (damage >> 2);
}

[[nodiscard]] constexpr std::int32_t battle_poison_reduction(std::int32_t damage) noexcept {
    return damage - (damage >> 2);
}

[[nodiscard]] constexpr std::int32_t battle_immune_damage(const BattleImmuneInput& in) noexcept {
    return in.immune ? 0 : in.damage;
}

[[nodiscard]] constexpr std::int32_t battle_critical_minimum_damage(const BattleMinimumDamageInput& in) noexcept {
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
