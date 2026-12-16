#pragma once

#include <algorithm>
#include <cstdint>

namespace bof3 {

// Shared by field records and battle copies. Each world can replace the
// adjustment, warning threshold or status rule without owning the record layout.
struct Vitals {
    enum class Gauge : std::uint8_t { Health, Ability, Willpower };
    enum class Action : std::uint8_t { Gain, Restore, Spend };
    struct Change {
        Gauge gauge;
        Action action;
        std::int64_t current, maximum, amount;
    };
    struct Result {
        std::int64_t value;
        bool applied;
    };

    [[nodiscard]] static constexpr Result adjust(Change change) noexcept {
        const auto [gauge, action, current, maximum, amount] = change;
        if (current < 0 || maximum < 0) return {current, false};
        // These field costs leave at least one point, even when the gauge started empty.
        if (action == Action::Spend)
            return {std::max<std::int64_t>(1, current - std::max<std::int64_t>(0, amount)), true};
        if (current == maximum || (action == Action::Gain && current > maximum)) return {current, false};
        if ((action == Action::Restore && amount == 0) || amount > maximum - current) return {maximum, true};
        return {std::max<std::int64_t>(0, current + amount), true};
    }

    // Restore clears the warning at exactly one quarter. Field regeneration
    // must pass the threshold before it can clear the same warning.
    [[nodiscard]] static constexpr bool warning(Action action, std::int64_t hp, std::int64_t maximum) noexcept {
        return action == Action::Restore ? hp < maximum / 4 : hp <= maximum / 4;
    }

    [[nodiscard]] static constexpr std::uint64_t clear_bits(std::uint64_t status, std::uint64_t mask) noexcept {
        return status & ~mask;
    }

    decltype(&adjust) update{adjust};
    decltype(&warning) low_hp{warning};
    decltype(&clear_bits) clear{clear_bits};

    [[nodiscard]] bool valid() const noexcept { return update && low_hp && clear; }
};

} // namespace bof3
