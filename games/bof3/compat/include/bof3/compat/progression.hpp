#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <span>

namespace bof3::compat {

// Retail character progression & equipment helper formulas from:
//   - src/overlays/menu/shared/Char_GetExpForLevel.inc.c
//   - src/engine/party/character/char_stats_add.c (Char_AddResistance, Char_AddPercent)
//   - src/engine/party/character/char_ability_get_cost.c (Char_AbilityGetCost)
//   - src/engine/party/character/char_apply_level_ups.c (Char_ApplyLevelUps)

inline constexpr std::uint8_t kAccessoryShamansRing = 0x19u; // 25
inline constexpr std::uint8_t kAccessorySpiritRing = 0x1Au;  // 26

// Char_GetExpForLevel: sums the first `level` EXP intervals; returns -1 for level >= 100.
[[nodiscard]] constexpr std::int32_t exp_for_level(std::span<const std::uint16_t> intervals,
                                                   std::uint8_t level) noexcept {
    if (level >= 100u) return -1;
    std::int32_t total = 0;
    for (std::uint8_t i = 0; i < level && i < intervals.size(); ++i) {
        total += intervals[i];
    }
    return total;
}

// Char_AddResistance: positive delta caps at 6 (Immune), negative floors at 0 (unless already >= 6),
// zero delta sets 7 (Absorb). Returns 1 if changed, 0 otherwise.
[[nodiscard]] constexpr std::int32_t add_resistance(std::uint8_t& counter, std::int8_t delta) noexcept {
    if (delta > 0) {
        if (counter >= 6u) return 0;
        const int next = static_cast<int>(counter) + static_cast<int>(delta);
        counter = static_cast<std::uint8_t>(next >= 7 ? 6 : next);
        return 1;
    }
    if (delta < 0) {
        if (counter >= 6u) return 0;
        const int next = static_cast<int>(counter) + static_cast<int>(delta);
        counter = static_cast<std::uint8_t>(next < 0 ? 0 : next);
        return 1;
    }
    if (counter >= 7u) return 0;
    counter = 7u;
    return 1;
}

// Char_AddPercent: clamps [0, 100]; if already 100 returns 0 unchanged.
[[nodiscard]] constexpr std::uint32_t add_percent(std::uint8_t& value, std::uint8_t delta) noexcept {
    if (value == 100u) return 0u;
    const auto next = static_cast<std::uint8_t>(value + delta);
    if (static_cast<std::int8_t>(next) < 0) {
        value = 0u;
    } else if (next >= 101u) {
        value = 100u;
    } else {
        value = next;
    }
    return 1u;
}

// Char_AbilityGetCost: Spirit Ring halves AP cost rounded up; Shaman's Ring takes 3/4 rounded up.
[[nodiscard]] constexpr std::uint32_t ability_ap_cost(std::uint32_t base_cost, bool has_spirit_ring,
                                                      bool has_shamans_ring) noexcept {
    if (has_spirit_ring) return (base_cost + 1u) >> 1u;
    if (has_shamans_ring) {
        const std::uint32_t scaled = 3u * base_cost;
        return (scaled & 3u) != 0u ? (scaled >> 2u) + 1u : (scaled >> 2u);
    }
    return base_cost;
}

// Char_ApplyLevelUps per-stat delta with master growth modifier: clamped at >= 0.
[[nodiscard]] constexpr std::int32_t level_up_stat_delta(std::int32_t base_gain, std::int32_t master_mod) noexcept {
    return std::max<std::int32_t>(0, base_gain + master_mod);
}

} // namespace bof3::compat
