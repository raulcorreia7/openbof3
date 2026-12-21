#pragma once

#include <bof3/types.hpp>

#include <algorithm>
#include <array>
#include <cstdint>
#include <span>

namespace bof3::compat {

// Battle_IsPartyAgilityHigh (0x801DB3A0) & Battle_IsEnemyAgilityHigh (0x801DB3E4):
// grants an EX Turn when agility >= 2 * opponent_average_agility AND agility >= opponent_max_agility.
[[nodiscard]] constexpr bool is_agility_high_for_ex_turn(i32 agility, i32 opponent_avg_agility,
                                                         i32 opponent_max_agility) noexcept {
    return (opponent_avg_agility * 2) <= agility && agility >= opponent_max_agility;
}

// Battle_CalcEscapeChance (0x8009BACC, battle/15/battle_escape.c):
// maps (avg_party_agl - avg_enemy_agl) to a 0..64 threshold compared against RANDOM_MASK(0x3F).
[[nodiscard]] constexpr u8 escape_chance(i32 agility_diff, u8 attempt, bool low_hp) noexcept {
    constexpr std::array<u8, 6> table{0x20u, 0x24u, 0x28u, 0x2cu, 0x30u, 0x34u};
    const i32 bucket = (agility_diff + 0x20) / 16;
    u32 result = 0;
    if (bucket < 0) {
        result = 0x1cu;
    } else if (bucket >= 6) {
        result = 0x38u;
    } else {
        result = table[static_cast<usize>(bucket)];
    }
    if (attempt == 2u) result += 8u;
    if (low_hp) result += 8u;
    return static_cast<u8>(std::min<u32>(result, 0x40u));
}

// Battle_CalcPartyDefense (0x801DCCB0, battle/03/battle_damage.c):
// average of the active party's mean defense and the target's own defense.
[[nodiscard]] constexpr i64 calc_party_defense(std::span<const i64> party_defenses, i64 target_defense) noexcept {
    if (party_defenses.empty()) return target_defense;
    i64 total = 0;
    for (const auto def : party_defenses) total += def;
    const i64 mean = total / static_cast<i64>(party_defenses.size());
    return (mean + target_defense) / 2;
}

// Battle_SetPoisonDamage (0x801DCEF8, battle/03/battle_damage.c):
// rounds hp / 10 to nearest integer without overflowing large HP values.
[[nodiscard]] constexpr i64 poison_damage(i64 hp) noexcept {
    if (hp <= 0) return 0;
    return hp / 10 + (hp % 10 >= 5 ? 1 : 0);
}

} // namespace bof3::compat
