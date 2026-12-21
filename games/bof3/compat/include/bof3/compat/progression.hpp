#pragma once

#include <bof3/types.hpp>

#include <algorithm>
#include <span>

namespace bof3::compat {

// Retail character progression & equipment helper formulas from:
//   - src/overlays/menu/shared/Char_GetExpForLevel.inc.c
//   - src/engine/party/character/char_stats_add.c (Char_AddResistance, Char_AddPercent)
//   - src/engine/party/character/char_ability_get_cost.c (Char_AbilityGetCost)
//   - src/engine/party/character/char_apply_level_ups.c (Char_ApplyLevelUps)

inline constexpr u8 kAccessoryShamansRing = 0x19u; // 25
inline constexpr u8 kAccessorySpiritRing = 0x1Au;  // 26

// Char_GetExpForLevel: sums the first `level` EXP intervals; returns -1 for level >= 100.
[[nodiscard]] constexpr i32 exp_for_level(std::span<const u16> intervals, u8 level) noexcept {
    if (level >= 100u) return -1;
    i32 total = 0;
    for (u8 i = 0; i < level && i < intervals.size(); ++i) {
        total += intervals[i];
    }
    return total;
}

// Char_AddResistance: positive delta caps at 6 (Immune), negative floors at 0 (unless already >= 6),
// zero delta sets 7 (Absorb). Returns 1 if changed, 0 otherwise.
[[nodiscard]] constexpr i32 add_resistance(u8& counter, i8 delta) noexcept {
    if (delta > 0) {
        if (counter >= 6u) return 0;
        const i32 next = static_cast<i32>(counter) + static_cast<i32>(delta);
        counter = static_cast<u8>(next >= 7 ? 6 : next);
        return 1;
    }
    if (delta < 0) {
        if (counter >= 6u) return 0;
        const i32 next = static_cast<i32>(counter) + static_cast<i32>(delta);
        counter = static_cast<u8>(next < 0 ? 0 : next);
        return 1;
    }
    if (counter >= 7u) return 0;
    counter = 7u;
    return 1;
}

// Char_AddPercent: clamps [0, 100]; if already 100 returns 0 unchanged.
[[nodiscard]] constexpr u32 add_percent(u8& value, u8 delta) noexcept {
    if (value == 100u) return 0u;
    const auto next = static_cast<u8>(value + delta);
    if (static_cast<i8>(next) < 0) {
        value = 0u;
    } else if (next >= 101u) {
        value = 100u;
    } else {
        value = next;
    }
    return 1u;
}

// Char_AbilityGetCost: Spirit Ring halves AP cost rounded up; Shaman's Ring takes 3/4 rounded up.
[[nodiscard]] constexpr u32 ability_ap_cost(u32 base_cost, bool has_spirit_ring, bool has_shamans_ring) noexcept {
    if (has_spirit_ring) return (base_cost + 1u) >> 1u;
    if (has_shamans_ring) {
        const u32 scaled = 3u * base_cost;
        return (scaled & 3u) != 0u ? (scaled >> 2u) + 1u : (scaled >> 2u);
    }
    return base_cost;
}

// Char_ApplyLevelUps per-stat delta with master growth modifier: clamped at >= 0.
[[nodiscard]] constexpr i32 level_up_stat_delta(i32 base_gain, i32 master_mod) noexcept {
    return std::max<i32>(0, base_gain + master_mod);
}

} // namespace bof3::compat
