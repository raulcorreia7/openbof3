#pragma once

#include <bof3/assets/schema/types.hpp>

#include <algorithm>

namespace bof3 {

// Shared by field records and battle copies. Each world can replace the
// adjustment, warning threshold or status rule without owning the record layout.
struct Vitals {
    enum class Gauge : u8 { Health, Ability, Willpower };
    enum class Action : u8 { Gain, Restore, Spend };
    struct Change {
        Gauge gauge{};
        Action action{};
        i64 current{}, maximum{}, amount{};
    };
    struct Result {
        i64 value{};
        bool applied{};
    };

    [[nodiscard]] static constexpr Result Adjust(const Change& change) noexcept {
        const auto [gauge, action, current, maximum, amount] = change;
        if (current < 0 || maximum < 0) return {current, false};
        // These field costs leave at least one point, even when the gauge started empty.
        if (action == Action::Spend) return {std::max<i64>(1, current - std::max<i64>(0, amount)), true};
        if (current == maximum || (action == Action::Gain && current > maximum)) return {current, false};
        if ((action == Action::Restore && amount == 0) || amount > maximum - current) return {maximum, true};
        return {std::max<i64>(0, current + amount), true};
    }

    static constexpr i64 kLowHpDivisor = 4;
    static constexpr u64 kConfusionPeriod = 40u;

    // Restore clears the warning at exactly one quarter. Field regeneration
    // must pass the threshold before it can clear the same warning.
    [[nodiscard]] static constexpr bool Warning(Action action, i64 hp, i64 maximum) noexcept {
        return action == Action::Restore ? hp < maximum / kLowHpDivisor : hp <= maximum / kLowHpDivisor;
    }

    [[nodiscard]] static constexpr u64 ClearBits(u64 status, u64 mask) noexcept { return status & ~mask; }

    enum class Ailment : u8 { Poison, Confusion };
    struct FieldTick {
        u64 remaining{}, damage{};
        bool expired{};
    };
    struct Equipment {
        enum class Group : u8 { Armor, Accessory };
        Group group{};
        u64 item{}, copies{};
    };

    // A new condition starts its own timer. Poison repeats, confusion expires once.
    [[nodiscard]] static constexpr FieldTick Advance(Ailment effect, u64 remaining, bool start) noexcept {
        constexpr u64 kPoisonPeriod = 10;
        const bool poison = effect == Ailment::Poison;
        if (start) return {poison ? kPoisonPeriod : kConfusionPeriod, 0, false};
        if (!remaining) return {};
        if (remaining > 1) return {remaining - 1, 0, false};
        return poison ? FieldTick{kPoisonPeriod, 1, true} : FieldTick{0, 0, true};
    }

    // Two copies of the same accessory grant a single recovery event.
    [[nodiscard]] static constexpr i64 Regeneration(const Equipment& gear) noexcept { return gear.copies ? 1 : 0; }

    struct FloorDamage {
        u64 hp, ap, status;
    };

    // Hazard priority comes from the ordered terrain records. Stop probing as
    // soon as one matches because a probe may change the active map cell.
    u32 (*hazard)(bool protected_floor, u32 count, i32 (*touching)(u32)) = [](bool protected_floor, u32 count,
                                                                              i32 (*touching)(u32)) {
        if (!protected_floor) {
            for (u32 row = 0; row < count; ++row) {
                if (touching(row)) return row;
            }
        }
        return count;
    };
    FloorDamage (*floor_damage)(u32 row, FloorDamage effect) noexcept = [](u32, FloorDamage effect) noexcept {
        return effect;
    };

    decltype(&Adjust) update{Adjust};
    decltype(&Warning) low_hp{Warning};
    decltype(&ClearBits) clear{ClearBits};
    decltype(&Advance) field_tick{Advance};
    decltype(&Regeneration) regenerate{Regeneration};

    [[nodiscard]] bool Valid() const noexcept {
        return update && low_hp && clear && field_tick && regenerate && hazard && floor_damage;
    }
};

} // namespace bof3
