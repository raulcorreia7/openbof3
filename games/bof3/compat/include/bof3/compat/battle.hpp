#pragma once

#include <algorithm>
#include <array>
#include <cstdint>
#include <span>

namespace bof3::compat {

// Battle_IsPartyAgilityHigh (0x801DB3A0) & Battle_IsEnemyAgilityHigh (0x801DB3E4):
// grants an EX Turn when agility >= 2 * opponent_average_agility AND agility >= opponent_max_agility.
[[nodiscard]] constexpr bool is_agility_high_for_ex_turn(std::int32_t agility, std::int32_t opponent_avg_agility,
                                                         std::int32_t opponent_max_agility) noexcept {
    return (opponent_avg_agility * 2) <= agility && agility >= opponent_max_agility;
}

// Battle_CalcEscapeChance (0x8009BACC, battle/15/battle_escape.c):
// maps (avg_party_agl - avg_enemy_agl) to a 0..64 threshold compared against RANDOM_MASK(0x3F).
[[nodiscard]] constexpr std::uint8_t escape_chance(std::int32_t agility_diff, std::uint8_t attempt,
                                                   bool has_speed_status) noexcept {
    constexpr std::array<std::uint8_t, 6> table{0x20u, 0x24u, 0x28u, 0x2cu, 0x30u, 0x34u};
    const std::int32_t bucket = (agility_diff + 0x20) / 16;
    std::uint32_t result = 0;
    if (bucket < 0) {
        result = 0x1cu;
    } else if (bucket >= 6) {
        result = 0x38u;
    } else {
        result = table[static_cast<std::size_t>(bucket)];
    }
    if (attempt == 2u) result += 8u;
    if (has_speed_status) result += 8u;
    return static_cast<std::uint8_t>(std::min<std::uint32_t>(result, 0x40u));
}

// Battle_CalcPartyDefense (0x801DCCB0, battle/03/battle_damage.c):
// average of the active party's mean defense and the target's own defense.
[[nodiscard]] constexpr std::int64_t calc_party_defense(std::span<const std::int64_t> party_defenses,
                                                        std::int64_t target_defense) noexcept {
    if (party_defenses.empty()) return target_defense;
    std::int64_t total = 0;
    for (const auto def : party_defenses) total += def;
    const std::int64_t mean = total / static_cast<std::int64_t>(party_defenses.size());
    return (mean + target_defense) / 2;
}

// Battle_SetPoisonDamage (0x801DCEF8, battle/03/battle_damage.c):
// rounds hp / 10 to nearest integer without overflowing large HP values.
[[nodiscard]] constexpr std::int64_t poison_damage(std::int64_t hp) noexcept {
    if (hp <= 0) return 0;
    return hp / 10 + (hp % 10 >= 5 ? 1 : 0);
}

} // namespace bof3::compat
