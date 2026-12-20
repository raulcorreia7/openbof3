#pragma once

#include <algorithm>
#include <cstdint>
#include <limits>

namespace bof3 {

// Persistent character growth values. HP and AP are capacities; current gauges
// remain in Vitals so field records and battle copies share one stat layout.
struct CharacterStats {
    std::int64_t hp{};
    std::int64_t ap{};
    std::int64_t strength{};
    std::int64_t defense{};
    std::int64_t agility{};
    std::int64_t intelligence{};
    std::int64_t level{1};
    std::int64_t experience{};

    [[nodiscard]] constexpr bool valid() const noexcept {
        return hp >= 0 && ap >= 0 && strength >= 0 && defense >= 0 && agility >= 0 && intelligence >= 0 && level >= 1 &&
               experience >= 0;
    }
};

// Nonnegative growth after game-specific modifiers are resolved.
struct StatGain {
    std::int64_t hp{};
    std::int64_t ap{};
    std::int64_t strength{};
    std::int64_t defense{};
    std::int64_t agility{};
    std::int64_t intelligence{};

    [[nodiscard]] constexpr bool valid() const noexcept {
        return hp >= 0 && ap >= 0 && strength >= 0 && defense >= 0 && agility >= 0 && intelligence >= 0;
    }
};

// Opt-in limits. Zero leaves a field unbounded; negative limits are invalid.
// Default construction therefore preserves uncapped independent-game values.
struct StatCaps {
    std::int64_t hp{};
    std::int64_t ap{};
    std::int64_t strength{};
    std::int64_t defense{};
    std::int64_t agility{};
    std::int64_t intelligence{};
    std::int64_t level{};
    std::int64_t experience{};

    [[nodiscard]] constexpr bool valid() const noexcept {
        return hp >= 0 && ap >= 0 && strength >= 0 && defense >= 0 && agility >= 0 && intelligence >= 0 && level >= 0 &&
               experience >= 0;
    }

    [[nodiscard]] constexpr CharacterStats apply(CharacterStats stats) const noexcept {
        stats.hp = limit_value(stats.hp, hp);
        stats.ap = limit_value(stats.ap, ap);
        stats.strength = limit_value(stats.strength, strength);
        stats.defense = limit_value(stats.defense, defense);
        stats.agility = limit_value(stats.agility, agility);
        stats.intelligence = limit_value(stats.intelligence, intelligence);
        stats.level = std::max<std::int64_t>(1, limit_value(stats.level, level));
        stats.experience = limit_value(stats.experience, experience);
        return stats;
    }

private:
    [[nodiscard]] static constexpr std::int64_t limit_value(std::int64_t value, std::int64_t limit) noexcept {
        if (value < 0) return 0;
        return limit > 0 && value > limit ? limit : value;
    }
};

namespace detail {

[[nodiscard]] constexpr std::int64_t room_for(std::int64_t current, std::int64_t limit) noexcept {
    if (limit > 0) return current >= limit ? 0 : limit - current;
    return std::numeric_limits<std::int64_t>::max() - current;
}

[[nodiscard]] constexpr std::int64_t add_gain(std::int64_t& stat, std::int64_t gain, std::int64_t limit) noexcept {
    const auto applied = std::min(gain, room_for(stat, limit));
    stat += applied;
    return applied;
}

} // namespace detail

[[nodiscard]] constexpr std::int64_t saturating_add(std::int64_t lhs, std::int64_t rhs) noexcept {
    constexpr auto maximum = std::numeric_limits<std::int64_t>::max();
    constexpr auto minimum = std::numeric_limits<std::int64_t>::min();
    if (rhs > 0 && lhs > maximum - rhs) return maximum;
    if (rhs < 0 && lhs < minimum - rhs) return minimum;
    return lhs + rhs;
}

[[nodiscard]] constexpr std::int64_t saturating_mul(std::int64_t lhs, std::int64_t rhs) noexcept {
    if (lhs == 0 || rhs == 0) return 0;

    constexpr auto maximum = std::numeric_limits<std::int64_t>::max();
    constexpr auto minimum = std::numeric_limits<std::int64_t>::min();
    if (lhs > 0) {
        if (rhs > 0) {
            if (lhs > maximum / rhs) return maximum;
        } else if (rhs < minimum / lhs) {
            return minimum;
        }
    } else if (rhs > 0) {
        if (lhs < minimum / rhs) return minimum;
    } else if (rhs < maximum / lhs) {
        return maximum;
    }
    return lhs * rhs;
}

// Adds nonnegative experience, saturating at the component width or the
// configured cap. Returns the amount actually applied.
[[nodiscard]] constexpr std::int64_t add_experience(CharacterStats& stats, std::int64_t amount,
                                                    const StatCaps& caps = {}) noexcept {
    if (!stats.valid() || !caps.valid() || amount <= 0) return 0;

    auto next = caps.apply(stats);
    const auto applied = std::min(amount, detail::room_for(next.experience, caps.experience));
    next.experience += applied;
    stats = next;
    return applied;
}

// Applies nonnegative growth with saturation and caps. Returns the actual
// delta so level-up UIs and rewards do not need to diff the whole record.
[[nodiscard]] constexpr StatGain apply_gain(CharacterStats& stats, const StatGain& gain,
                                            const StatCaps& caps = {}) noexcept {
    if (!stats.valid() || !gain.valid() || !caps.valid()) return {};

    auto next = caps.apply(stats);
    const StatGain applied{
        .hp = detail::add_gain(next.hp, gain.hp, caps.hp),
        .ap = detail::add_gain(next.ap, gain.ap, caps.ap),
        .strength = detail::add_gain(next.strength, gain.strength, caps.strength),
        .defense = detail::add_gain(next.defense, gain.defense, caps.defense),
        .agility = detail::add_gain(next.agility, gain.agility, caps.agility),
        .intelligence = detail::add_gain(next.intelligence, gain.intelligence, caps.intelligence),
    };
    stats = next;
    return applied;
}

// Raises level by one and applies its growth. A capped or overflowing level
// rejects the whole update without mutating the component.
[[nodiscard]] constexpr bool level_up(CharacterStats& stats, const StatGain& gain, const StatCaps& caps = {}) noexcept {
    if (!stats.valid() || !gain.valid() || !caps.valid()) return false;

    auto next = caps.apply(stats);
    if (next.level == std::numeric_limits<std::int64_t>::max()) return false;
    if (caps.level > 0 && next.level >= caps.level) return false;

    ++next.level;
    (void)apply_gain(next, gain, caps);
    stats = next;
    return true;
}

} // namespace bof3
