#pragma once

#include <engine/core/strings.hpp>
#include <engine/core/types.hpp>

#include <algorithm>
#include <array>
#include <limits>
#include <span>

namespace bof3 {

using namespace engine::types;
using engine::core::StrView;

// Accessory record indices that discount ability AP costs.
inline constexpr u32 kAccessoryShamansRing = 25u;
inline constexpr u32 kAccessorySpiritRing = 26u;

// Elemental bitmask constants shared by spells, dragon forms, and resistance tables.
inline constexpr u16 kElementFire = 1u << 0u;
inline constexpr u16 kElementFrost = 1u << 1u;
inline constexpr u16 kElementElectric = 1u << 2u;
inline constexpr u16 kElementEarth = 1u << 3u;
inline constexpr u16 kElementWind = 1u << 4u;
inline constexpr u16 kElementHoly = 1u << 5u;
inline constexpr u16 kElementPsionic = 1u << 6u;
inline constexpr u16 kElementStatus = 1u << 7u;
inline constexpr u16 kElementDeath = 1u << 8u;

// --- Shop pricing ---

[[nodiscard]] constexpr i64 shop_buy_price(i64 base, u32 percent) noexcept {
    if (base < 0 || percent > 100u) return -1;
    const i64 pct = static_cast<i64>(percent);
    return std::max<i64>(1, (base / 100) * pct + (base % 100) * pct / 100);
}

[[nodiscard]] constexpr i64 shop_sell_price(i64 base, u32 category, u32 item, bool antique) noexcept {
    if (base < 0) return -1;
    if (antique && category == 0u && item >= 43u && item <= 54u) {
        if (base > std::numeric_limits<i64>::max() / 50) return -1;
        return base * 50;
    }
    return base / 2;
}

// --- Battle combat math ---

[[nodiscard]] constexpr bool is_agility_high_for_ex_turn(i32 agility, i32 opponent_avg_agility,
                                                         i32 opponent_max_agility) noexcept {
    return (opponent_avg_agility * 2) <= agility && agility >= opponent_max_agility;
}

[[nodiscard]] constexpr u8 battle_escape_chance(i32 agility_diff, u8 attempt, bool has_speed_status) noexcept {
    const i32 bucket = std::clamp((agility_diff + 32) / 16, -1, 6);
    u32 result = static_cast<u32>(32 + 4 * bucket);
    if (attempt == 2u) result += 8u;
    if (has_speed_status) result += 8u;
    return static_cast<u8>(std::min<u32>(result, 64u));
}

[[nodiscard]] constexpr i64 battle_party_defense(i64 party_def_sum, usize party_count, i64 target_defense) noexcept {
    if (party_count == 0u) return target_defense;
    const i64 mean = party_def_sum / static_cast<i64>(party_count);
    return (mean + target_defense) / 2;
}

[[nodiscard]] constexpr i64 battle_poison_damage(i64 hp) noexcept {
    if (hp <= 0) return 0;
    return hp / 10 + (hp % 10 >= 5 ? 1 : 0);
}

// --- Character progression & AP rings ---

[[nodiscard]] constexpr i32 exp_for_level(std::span<const u16> intervals, u8 level) noexcept {
    if (level >= 100u) return -1;
    i32 total = 0;
    for (u8 i = 0u; i < level && i < intervals.size(); ++i) {
        total += intervals[i];
    }
    return total;
}

[[nodiscard]] constexpr i32 apply_resistance_delta(u8& rank, i8 delta) noexcept {
    if (delta > 0) {
        if (rank >= 6u) return 0;
        const i32 next = static_cast<i32>(rank) + static_cast<i32>(delta);
        rank = static_cast<u8>(std::min(6, next));
        return 1;
    }
    if (delta < 0) {
        if (rank >= 6u) return 0;
        const i32 next = static_cast<i32>(rank) + static_cast<i32>(delta);
        rank = static_cast<u8>(std::max(0, next));
        return 1;
    }
    if (rank >= 7u) return 0;
    rank = 7u;
    return 1;
}

[[nodiscard]] constexpr u32 apply_percent_delta(u8& value, u8 delta) noexcept {
    if (value == 100u) return 0u;
    const auto next = static_cast<u8>(value + delta);
    if (static_cast<i8>(next) < 0) {
        value = 0u;
    } else if (next > 100u) {
        value = 100u;
    } else {
        value = next;
    }
    return 1u;
}

[[nodiscard]] constexpr u32 ability_ap_cost(u32 base_cost, bool has_spirit_ring, bool has_shamans_ring) noexcept {
    if (has_spirit_ring) return (base_cost + 1u) / 2u;
    if (has_shamans_ring) return (3u * base_cost + 3u) / 4u;
    return base_cost;
}

[[nodiscard]] constexpr i32 level_up_stat_delta(i32 base_gain, i32 master_mod) noexcept {
    return std::max<i32>(0, base_gain + master_mod);
}

// --- Dragon forms, elemental resistances, and healing ---

[[nodiscard]] constexpr i8 dragon_affinity_bonus(i8 affinity) noexcept {
    constexpr std::array<i8, 5> kBonuses{-5, -2, 0, 3, 6};
    const int idx = std::clamp(static_cast<int>(affinity) + 2, 0, 4);
    return kBonuses[static_cast<usize>(idx)];
}

[[nodiscard]] constexpr i16 element_damage_percent(const std::array<u8, 9>& ranks, u16 element_mask) noexcept {
    constexpr std::array<i16, 8> kRates{300, 200, 100, 75, 50, 25, 0, -100};
    i32 total = 0;
    for (usize i = 0; i < 5u; ++i) {
        if ((element_mask & (1u << i)) != 0u) {
            const u8 r = ranks[i] < 8u ? ranks[i] : 2u;
            total += kRates[r];
        }
    }
    return static_cast<i16>(total);
}

[[nodiscard]] constexpr i16 element_status_hit_percent(const std::array<u8, 9>& ranks, u16 element_mask) noexcept {
    constexpr std::array<i16, 8> kHitRates{-1, 150, 100, 75, 50, 25, 0, 0};
    if ((element_mask & (kElementPsionic | kElementStatus | kElementDeath)) == 0u) return -1;
    i32 value = 0;
    if ((element_mask & kElementPsionic) != 0u) value = kHitRates[ranks[6] < 8u ? ranks[6] : 2u];
    if ((element_mask & kElementStatus) != 0u) value = kHitRates[ranks[7] < 8u ? ranks[7] : 2u];
    if ((element_mask & kElementDeath) != 0u) value = kHitRates[ranks[8] < 8u ? ranks[8] : 2u];
    return static_cast<i16>(value);
}

[[nodiscard]] constexpr i16 element_mental_damage_percent(const std::array<u8, 9>& ranks, u16 element_mask) noexcept {
    constexpr std::array<i16, 8> kDmgRates{300, 200, 100, 75, 50, 25, 0, -100};
    i32 value = 0;
    if ((element_mask & kElementPsionic) != 0u) value = kDmgRates[ranks[6] < 8u ? ranks[6] : 2u];
    if ((element_mask & kElementStatus) != 0u) value = kDmgRates[ranks[7] < 8u ? ranks[7] : 2u];
    if ((element_mask & kElementDeath) != 0u) value = kDmgRates[ranks[8] < 8u ? ranks[8] : 2u];
    return static_cast<i16>(value);
}

[[nodiscard]] constexpr i16 holy_hit_percent(const std::array<u8, 9>& ranks, u16 rule_mask) noexcept {
    constexpr std::array<i16, 8> kHolyRates{-1, 200, 100, 50, 25, 0, 0, 0};
    if ((rule_mask & kElementHoly) == 0u) return 0;
    return kHolyRates[ranks[5] < 8u ? ranks[5] : 5u];
}

// Returns negative amount to heal and positive amount to harm undead.
[[nodiscard]] constexpr i16 calculate_heal_amount(u8 power, u16 caster_intl, u8 holy_rank) noexcept {
    constexpr std::array<i16, 8> kHealRates{-300, -200, -100, 0, 50, 100, 200, 400};
    const u32 rate = static_cast<u32>(caster_intl) + 100u;
    const i32 scale = static_cast<i32>(rate * 100u);
    i32 amount = static_cast<i32>((static_cast<u32>(power) * static_cast<u32>(scale)) / 100u);
    const u8 idx = holy_rank < 8u ? holy_rank : 5u;
    amount = (amount * kHealRates[idx]) / 10000;
    return static_cast<i16>(-amount);
}

[[nodiscard]] constexpr usize dragon_sprite_slot(StrView form_id, StrView splice_id) noexcept {
    constexpr usize kNone = ~usize{0};
    const StrView key = !splice_id.empty() ? splice_id : form_id;
    if (key == "whelp" || key == "whelp_failure" || key == "wildfire" || key == "flame_whelp" ||
        key == "radiance_whelp" || key == "shadow_whelp")
        return 46u;
    if (key == "dragon") return 34u;
    if (key == "pygmy") return 35u;
    if (key == "hybrid_6" || key == "hybrid_7") return 36u;
    if (key == "hybrid_0" || key == "hybrid_1" || key == "hybrid") return 37u;
    if (key == "tiamat") return 38u;
    if (key == "hybrid_2" || key == "hybrid_3") return 39u;
    if (key == "behemoth") return 40u;
    if (key == "warrior") return 41u;
    if (key == "hybrid_8" || key == "hybrid_9") return 42u;
    if (key == "kaiser_controlled" || key == "kaiser_berserk" || key == "kaiser_failure" || key == "kaiser") return 53u;
    if (key == "weretiger") return 54u;
    // Paired and elemental dragon variants map to the extended sprite bank (slots 55..63).
    if (key == "trygon" || key == "frost_dragon" || key == "thunder_dragon") return 55u;
    if (key == "frost_pygmy" || key == "thunder_pygmy" || key == "pygmy_alt") return 56u;
    if (key == "hybrid_6_alt" || key == "hybrid_7_alt") return 57u;
    if (key == "hybrid_0_alt" || key == "hybrid_1_alt") return 58u;
    if (key == "frost_tiamat" || key == "thunder_tiamat" || key == "tiamat_alt") return 59u;
    if (key == "hybrid_2_alt" || key == "hybrid_3_alt") return 60u;
    if (key == "mammoth" || key == "frost_behemoth" || key == "thunder_behemoth") return 61u;
    if (key == "myrmidon" || key == "frost_warrior" || key == "thunder_warrior") return 62u;
    if (key == "hybrid_8_alt" || key == "hybrid_9_alt") return 63u;
    if (key.starts_with("frost_")) return 55u;
    if (key.starts_with("thunder_")) return 56u;
    return kNone;
}

} // namespace bof3
