#pragma once

#include <bof3/assets/schema/types.hpp>

#include <algorithm>
#include <cstdint>
#include <limits>

namespace bof3 {

// Persistent character growth values. HP and AP are capacities; current gauges
// remain in Vitals so field records and battle copies share one stat layout.
struct CharacterStats {
    i64 hp{};
    i64 ap{};
    i64 strength{};
    i64 defense{};
    i64 agility{};
    i64 intelligence{};
    i64 level{1};
    i64 experience{};

    [[nodiscard]] constexpr bool Valid() const noexcept {
        return hp >= 0 && ap >= 0 && strength >= 0 && defense >= 0 && agility >= 0 && intelligence >= 0 && level >= 1 &&
               experience >= 0;
    }
};

// Nonnegative growth after game-specific modifiers are resolved.
struct StatGain {
    i64 hp{};
    i64 ap{};
    i64 strength{};
    i64 defense{};
    i64 agility{};
    i64 intelligence{};

    [[nodiscard]] constexpr bool Valid() const noexcept {
        return hp >= 0 && ap >= 0 && strength >= 0 && defense >= 0 && agility >= 0 && intelligence >= 0;
    }
};

// Opt-in limits. Zero leaves a field unbounded; negative limits are invalid.
// Default construction therefore preserves uncapped independent-game values.
struct StatCaps {
    i64 hp{};
    i64 ap{};
    i64 strength{};
    i64 defense{};
    i64 agility{};
    i64 intelligence{};
    i64 level{};
    i64 experience{};

    [[nodiscard]] constexpr bool Valid() const noexcept {
        return hp >= 0 && ap >= 0 && strength >= 0 && defense >= 0 && agility >= 0 && intelligence >= 0 && level >= 0 &&
               experience >= 0;
    }

    [[nodiscard]] constexpr CharacterStats Apply(CharacterStats stats) const noexcept {
        stats.hp = LimitValue(stats.hp, hp);
        stats.ap = LimitValue(stats.ap, ap);
        stats.strength = LimitValue(stats.strength, strength);
        stats.defense = LimitValue(stats.defense, defense);
        stats.agility = LimitValue(stats.agility, agility);
        stats.intelligence = LimitValue(stats.intelligence, intelligence);
        stats.level = std::max<i64>(1, LimitValue(stats.level, level));
        stats.experience = LimitValue(stats.experience, experience);
        return stats;
    }

private:
    [[nodiscard]] static constexpr i64 LimitValue(i64 value, i64 limit) noexcept {
        if (value < 0) return 0;
        return limit > 0 && value > limit ? limit : value;
    }
};

namespace internal {

[[nodiscard]] constexpr i64 RoomFor(i64 current, i64 limit) noexcept {
    if (limit > 0) return current >= limit ? 0 : limit - current;
    return std::numeric_limits<i64>::max() - current;
}

[[nodiscard]] constexpr i64 AddGain(i64& stat, i64 gain, i64 limit) noexcept {
    const auto applied = std::min(gain, RoomFor(stat, limit));
    stat += applied;
    return applied;
}

} // namespace internal

[[nodiscard]] constexpr i64 SaturatingAdd(i64 lhs, i64 rhs) noexcept {
    constexpr auto kMaximum = std::numeric_limits<i64>::max();
    constexpr auto kMinimum = std::numeric_limits<i64>::min();
    if (rhs > 0 && lhs > kMaximum - rhs) return kMaximum;
    if (rhs < 0 && lhs < kMinimum - rhs) return kMinimum;
    return lhs + rhs;
}

[[nodiscard]] constexpr i64 SaturatingMul(i64 lhs, i64 rhs) noexcept {
    if (lhs == 0 || rhs == 0) return 0;

    constexpr auto kMaximum = std::numeric_limits<i64>::max();
    constexpr auto kMinimum = std::numeric_limits<i64>::min();
    if (lhs > 0) {
        if (rhs > 0) {
            if (lhs > kMaximum / rhs) return kMaximum;
        } else if (rhs < kMinimum / lhs) {
            return kMinimum;
        }
    } else if (rhs > 0) {
        if (lhs < kMinimum / rhs) return kMinimum;
    } else if (rhs < kMaximum / lhs) {
        return kMaximum;
    }
    return lhs * rhs;
}

// Adds nonnegative experience, saturating at the component width or the
// configured cap. Returns the amount actually applied.
[[nodiscard]] constexpr i64 AddExperience(CharacterStats& stats, i64 amount, const StatCaps& caps = {}) noexcept {
    if (!stats.Valid() || !caps.Valid() || amount <= 0) return 0;

    auto next = caps.Apply(stats);
    const auto applied = std::min(amount, internal::RoomFor(next.experience, caps.experience));
    next.experience += applied;
    stats = next;
    return applied;
}

// Applies nonnegative growth with saturation and caps. Returns the actual
// delta so level-up UIs and rewards do not need to diff the whole record.
[[nodiscard]] constexpr StatGain ApplyGain(CharacterStats& stats, const StatGain& gain,
                                           const StatCaps& caps = {}) noexcept {
    if (!stats.Valid() || !gain.Valid() || !caps.Valid()) return {};

    auto next = caps.Apply(stats);
    const StatGain applied{
        .hp = internal::AddGain(next.hp, gain.hp, caps.hp),
        .ap = internal::AddGain(next.ap, gain.ap, caps.ap),
        .strength = internal::AddGain(next.strength, gain.strength, caps.strength),
        .defense = internal::AddGain(next.defense, gain.defense, caps.defense),
        .agility = internal::AddGain(next.agility, gain.agility, caps.agility),
        .intelligence = internal::AddGain(next.intelligence, gain.intelligence, caps.intelligence),
    };
    stats = next;
    return applied;
}

// Raises level by one and applies its growth. A capped or overflowing level
// rejects the whole update without mutating the component.
[[nodiscard]] constexpr bool LevelUp(CharacterStats& stats, const StatGain& gain, const StatCaps& caps = {}) noexcept {
    if (!stats.Valid() || !gain.Valid() || !caps.Valid()) return false;

    auto next = caps.Apply(stats);
    if (next.level == std::numeric_limits<i64>::max()) return false;
    if (caps.level > 0 && next.level >= caps.level) return false;

    ++next.level;
    (void)ApplyGain(next, gain, caps);
    stats = next;
    return true;
}

} // namespace bof3
