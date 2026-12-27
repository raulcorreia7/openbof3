#pragma once

#include <bof3/assets/schema/types.hpp>
#include <bof3/systems/battle/ability_rules.hpp>
#include <bof3/systems/battle/combat_formulas.hpp>
#include <bof3/systems/party/shop_prices.hpp>
#include <engine/core/math.hpp>
#include <engine/core/strings.hpp>

#include <algorithm>
#include <array>
#include <span>

namespace bof3 {

using ::core::i16;
using ::core::i32;
using ::core::i8;
using ::core::StrView;
using ::core::u16;
using ::core::u32;
using ::core::u8;
using ::core::usize;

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

// Progression, resistance, affinity, and healing bounds.
inline constexpr u8 kMaxCharacterLevel = 100u;
inline constexpr i32 kInvalidExpTotal = -1;
inline constexpr u8 kMaxResistRank = 6u;
inline constexpr u8 kImmuneResistRank = 7u;
inline constexpr u8 kMaxPercentValue = 100u;
inline constexpr usize kAffinityRankCount = 5u;
inline constexpr i32 kAffinityIndexOffset = 2;
inline constexpr i32 kMaxAffinityIndex = 4;
inline constexpr usize kElementRankCount = 9u;
inline constexpr usize kPrimaryElementCount = 5u;
inline constexpr usize kResistRateCount = 8u;
inline constexpr u8 kDefaultElementRank = 2u;
inline constexpr u8 kDefaultHolyRank = 5u;
inline constexpr usize kRankIndexHoly = 5u;
inline constexpr usize kRankIndexPsionic = 6u;
inline constexpr usize kRankIndexStatus = 7u;
inline constexpr usize kRankIndexDeath = 8u;
inline constexpr u32 kHealBaseIntOffset = 100u;
inline constexpr u32 kHealScaleFactor = 100u;
inline constexpr i32 kHealRateDivisor = 10000;

// Dragon battle sprite bank slots.
inline constexpr usize kNoDragonSpriteSlot = ~usize{0};
inline constexpr usize kSlotDragon = 34u;
inline constexpr usize kSlotPygmy = 35u;
inline constexpr usize kSlotHybrid67 = 36u;
inline constexpr usize kSlotHybrid01 = 37u;
inline constexpr usize kSlotTiamat = 38u;
inline constexpr usize kSlotHybrid23 = 39u;
inline constexpr usize kSlotBehemoth = 40u;
inline constexpr usize kSlotWarrior = 41u;
inline constexpr usize kSlotHybrid89 = 42u;
inline constexpr usize kSlotWhelp = 46u;
inline constexpr usize kSlotKaiser = 53u;
inline constexpr usize kSlotWeretiger = 54u;
inline constexpr usize kSlotDragonAlt = 55u;
inline constexpr usize kSlotPygmyAlt = 56u;
inline constexpr usize kSlotHybrid67Alt = 57u;
inline constexpr usize kSlotHybrid01Alt = 58u;
inline constexpr usize kSlotTiamatAlt = 59u;
inline constexpr usize kSlotHybrid23Alt = 60u;
inline constexpr usize kSlotBehemothAlt = 61u;
inline constexpr usize kSlotWarriorAlt = 62u;
inline constexpr usize kSlotHybrid89Alt = 63u;

namespace internal {

struct DragonSpriteEntry {
    StrView key{};
    usize slot{};
};

inline constexpr std::array<i8, kAffinityRankCount> kDragonAffinityBonuses{-5, -2, 0, 3, 6};
inline constexpr std::array<i16, kResistRateCount> kElementDamageRates{300, 200, 100, 75, 50, 25, 0, -100};
inline constexpr std::array<i16, kResistRateCount> kStatusHitRates{-1, 150, 100, 75, 50, 25, 0, 0};
inline constexpr std::array<i16, kResistRateCount> kHolyHitRates{-1, 200, 100, 50, 25, 0, 0, 0};
inline constexpr std::array<i16, kResistRateCount> kHealRates{-300, -200, -100, 0, 50, 100, 200, 400};

inline constexpr auto kDragonSpriteTable = std::to_array<DragonSpriteEntry>({
    {"whelp", kSlotWhelp},
    {"whelp_failure", kSlotWhelp},
    {"wildfire", kSlotWhelp},
    {"flame_whelp", kSlotWhelp},
    {"radiance_whelp", kSlotWhelp},
    {"shadow_whelp", kSlotWhelp},
    {"dragon", kSlotDragon},
    {"pygmy", kSlotPygmy},
    {"hybrid_6", kSlotHybrid67},
    {"hybrid_7", kSlotHybrid67},
    {"hybrid_0", kSlotHybrid01},
    {"hybrid_1", kSlotHybrid01},
    {"hybrid", kSlotHybrid01},
    {"tiamat", kSlotTiamat},
    {"hybrid_2", kSlotHybrid23},
    {"hybrid_3", kSlotHybrid23},
    {"behemoth", kSlotBehemoth},
    {"warrior", kSlotWarrior},
    {"hybrid_8", kSlotHybrid89},
    {"hybrid_9", kSlotHybrid89},
    {"kaiser_controlled", kSlotKaiser},
    {"kaiser_berserk", kSlotKaiser},
    {"kaiser_failure", kSlotKaiser},
    {"kaiser", kSlotKaiser},
    {"weretiger", kSlotWeretiger},
    // Paired and elemental dragon variants map to the extended sprite bank (slots 55..63).
    {"trygon", kSlotDragonAlt},
    {"frost_dragon", kSlotDragonAlt},
    {"thunder_dragon", kSlotDragonAlt},
    {"frost_pygmy", kSlotPygmyAlt},
    {"thunder_pygmy", kSlotPygmyAlt},
    {"pygmy_alt", kSlotPygmyAlt},
    {"hybrid_6_alt", kSlotHybrid67Alt},
    {"hybrid_7_alt", kSlotHybrid67Alt},
    {"hybrid_0_alt", kSlotHybrid01Alt},
    {"hybrid_1_alt", kSlotHybrid01Alt},
    {"frost_tiamat", kSlotTiamatAlt},
    {"thunder_tiamat", kSlotTiamatAlt},
    {"tiamat_alt", kSlotTiamatAlt},
    {"hybrid_2_alt", kSlotHybrid23Alt},
    {"hybrid_3_alt", kSlotHybrid23Alt},
    {"mammoth", kSlotBehemothAlt},
    {"frost_behemoth", kSlotBehemothAlt},
    {"thunder_behemoth", kSlotBehemothAlt},
    {"myrmidon", kSlotWarriorAlt},
    {"frost_warrior", kSlotWarriorAlt},
    {"thunder_warrior", kSlotWarriorAlt},
    {"hybrid_8_alt", kSlotHybrid89Alt},
    {"hybrid_9_alt", kSlotHybrid89Alt},
});

} // namespace internal

// Character progression and AP rings.

[[nodiscard]] constexpr i32 ExpForLevel(std::span<const u16> intervals, u8 level) noexcept {
    if (level >= kMaxCharacterLevel) return kInvalidExpTotal;
    i32 total = 0;
    for (u8 i = 0u; i < level && i < intervals.size(); ++i) {
        total += intervals[i];
    }
    return total;
}

[[nodiscard]] constexpr ::core::i64 ExpForLevelUnlocked(std::span<const u16> intervals, ::core::i64 level) noexcept {
    if (level <= 0) return 0;
    ::core::i64 total = 0;
    const auto table_n = static_cast<::core::i64>(intervals.size());
    const ::core::i64 capped = std::min(level, table_n);
    for (::core::i64 i = 0; i < capped; ++i) {
        total += intervals[static_cast<usize>(i)];
    }
    if (level > table_n) {
        constexpr ::core::i64 kFallbackPostTableStep = 16000;
        const ::core::i64 step = (!intervals.empty() && intervals.back() > 0u)
                                     ? static_cast<::core::i64>(intervals.back())
                                     : kFallbackPostTableStep;
        total += (level - table_n) * step;
    }
    return total;
}

[[nodiscard]] constexpr i32 ApplyResistanceDelta(u8& rank, i8 delta) noexcept {
    if (delta > 0) {
        if (rank >= kMaxResistRank) return 0;
        const i32 next = static_cast<i32>(rank) + static_cast<i32>(delta);
        rank = static_cast<u8>(std::min<i32>(kMaxResistRank, next));
        return 1;
    }
    if (delta < 0) {
        if (rank >= kMaxResistRank) return 0;
        const i32 next = static_cast<i32>(rank) + static_cast<i32>(delta);
        rank = static_cast<u8>(std::max<i32>(0, next));
        return 1;
    }
    if (rank >= kImmuneResistRank) return 0;
    rank = kImmuneResistRank;
    return 1;
}

[[nodiscard]] constexpr u32 ApplyPercentDelta(u8& value, u8 delta) noexcept {
    if (value == kMaxPercentValue) return 0u;
    const auto next = static_cast<u8>(value + delta);
    if (static_cast<i8>(next) < 0) {
        value = 0u;
    } else if (next > kMaxPercentValue) {
        value = kMaxPercentValue;
    } else {
        value = next;
    }
    return 1u;
}

[[nodiscard]] constexpr i32 LevelUpStatDelta(i32 base_gain, i32 master_mod) noexcept {
    return std::max<i32>(0, base_gain + master_mod);
}

// Dragon forms, elemental resistances, and healing.

[[nodiscard]] constexpr i8 DragonAffinityBonus(i8 affinity) noexcept {
    const i32 idx = std::clamp<i32>(static_cast<i32>(affinity) + kAffinityIndexOffset, 0, kMaxAffinityIndex);
    return internal::kDragonAffinityBonuses[static_cast<usize>(idx)];
}

[[nodiscard]] constexpr i16 ElementDamagePercent(const std::array<u8, kElementRankCount>& ranks,
                                                 u16 element_mask) noexcept {
    i32 total = 0;
    for (usize i = 0; i < kPrimaryElementCount; ++i) {
        if ((element_mask & (1u << i)) != 0u) {
            const u8 rank = ranks[i] < kResistRateCount ? ranks[i] : kDefaultElementRank;
            total += internal::kElementDamageRates[rank];
        }
    }
    return static_cast<i16>(total);
}

[[nodiscard]] constexpr i16 ElementStatusHitPercent(const std::array<u8, kElementRankCount>& ranks,
                                                    u16 element_mask) noexcept {
    if ((element_mask & (kElementPsionic | kElementStatus | kElementDeath)) == 0u) return -1;
    i32 value = 0;
    if ((element_mask & kElementPsionic) != 0u) {
        value = internal::kStatusHitRates[ranks[kRankIndexPsionic] < kResistRateCount ? ranks[kRankIndexPsionic]
                                                                                      : kDefaultElementRank];
    }
    if ((element_mask & kElementStatus) != 0u) {
        value = internal::kStatusHitRates[ranks[kRankIndexStatus] < kResistRateCount ? ranks[kRankIndexStatus]
                                                                                     : kDefaultElementRank];
    }
    if ((element_mask & kElementDeath) != 0u) {
        value = internal::kStatusHitRates[ranks[kRankIndexDeath] < kResistRateCount ? ranks[kRankIndexDeath]
                                                                                    : kDefaultElementRank];
    }
    return static_cast<i16>(value);
}

[[nodiscard]] constexpr i16 ElementMentalDamagePercent(const std::array<u8, kElementRankCount>& ranks,
                                                       u16 element_mask) noexcept {
    i32 value = 0;
    if ((element_mask & kElementPsionic) != 0u) {
        value = internal::kElementDamageRates[ranks[kRankIndexPsionic] < kResistRateCount ? ranks[kRankIndexPsionic]
                                                                                          : kDefaultElementRank];
    }
    if ((element_mask & kElementStatus) != 0u) {
        value = internal::kElementDamageRates[ranks[kRankIndexStatus] < kResistRateCount ? ranks[kRankIndexStatus]
                                                                                         : kDefaultElementRank];
    }
    if ((element_mask & kElementDeath) != 0u) {
        value = internal::kElementDamageRates[ranks[kRankIndexDeath] < kResistRateCount ? ranks[kRankIndexDeath]
                                                                                        : kDefaultElementRank];
    }
    return static_cast<i16>(value);
}

[[nodiscard]] constexpr i16 HolyHitPercent(const std::array<u8, kElementRankCount>& ranks, u16 rule_mask) noexcept {
    if ((rule_mask & kElementHoly) == 0u) return 0;
    return internal::kHolyHitRates[ranks[kRankIndexHoly] < kResistRateCount ? ranks[kRankIndexHoly] : kDefaultHolyRank];
}

// Returns negative amount to heal and positive amount to harm undead.
[[nodiscard]] constexpr i16 CalculateHealAmount(u8 power, u16 caster_intl, u8 holy_rank) noexcept {
    const u32 rate = static_cast<u32>(caster_intl) + kHealBaseIntOffset;
    const i32 scale = static_cast<i32>(rate * kHealScaleFactor);
    i32 amount = static_cast<i32>((static_cast<u32>(power) * static_cast<u32>(scale)) / kHealScaleFactor);
    const u8 idx = holy_rank < kResistRateCount ? holy_rank : kDefaultHolyRank;
    amount = (amount * internal::kHealRates[idx]) / kHealRateDivisor;
    return static_cast<i16>(-amount);
}

[[nodiscard]] constexpr usize DragonSpriteSlot(StrView form_id, StrView splice_id) noexcept {
    const StrView key = !splice_id.empty() ? splice_id : form_id;
    for (const auto& entry : internal::kDragonSpriteTable) {
        if (key == entry.key) return entry.slot;
    }
    if (key.starts_with("frost_")) return kSlotDragonAlt;
    if (key.starts_with("thunder_")) return kSlotPygmyAlt;
    return kNoDragonSpriteSlot;
}

} // namespace bof3
