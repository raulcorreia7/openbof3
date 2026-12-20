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

    [[nodiscard]] static constexpr Result adjust(const Change& change) noexcept {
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

    enum class Ailment : std::uint8_t { Poison, Confusion };
    struct FieldTick {
        std::uint64_t remaining, damage;
        bool expired;
    };
    struct Equipment {
        enum class Group : std::uint8_t { Armor, Accessory };
        Group group;
        std::uint64_t item, copies;
    };

    // A new condition starts its own timer. Poison repeats, confusion expires once.
    [[nodiscard]] static constexpr FieldTick advance(Ailment effect, std::uint64_t remaining, bool start) noexcept {
        constexpr std::uint64_t poison_period = 10;
        const bool poison = effect == Ailment::Poison;
        if (start) return {poison ? poison_period : 40u, 0, false};
        if (!remaining) return {};
        if (remaining > 1) return {remaining - 1, 0, false};
        return poison ? FieldTick{poison_period, 1, true} : FieldTick{0, 0, true};
    }

    // Two copies of the same accessory grant a single recovery event.
    [[nodiscard]] static constexpr std::int64_t regeneration(const Equipment& gear) noexcept {
        return gear.copies ? 1 : 0;
    }

    struct FloorDamage {
        std::uint64_t hp, ap, status;
    };

    // Hazard priority comes from the ordered terrain records. Stop probing as
    // soon as one matches because a probe may change the active map cell.
    unsigned (*hazard)(bool protected_floor, unsigned count, int (*touching)(unsigned)) =
        [](bool protected_floor, unsigned count, int (*touching)(unsigned)) {
            if (!protected_floor) {
                for (unsigned row = 0; row < count; ++row) {
                    if (touching(row)) return row;
                }
            }
            return count;
        };
    FloorDamage (*floor_damage)(unsigned row, FloorDamage effect) noexcept = [](unsigned, FloorDamage effect) noexcept {
        return effect;
    };

    decltype(&adjust) update{adjust};
    decltype(&warning) low_hp{warning};
    decltype(&clear_bits) clear{clear_bits};
    decltype(&advance) field_tick{advance};
    decltype(&regeneration) regenerate{regeneration};

    [[nodiscard]] bool valid() const noexcept {
        return update && low_hp && clear && field_tick && regenerate && hazard && floor_damage;
    }
};

} // namespace bof3
