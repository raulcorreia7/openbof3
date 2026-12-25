#pragma once

#include <bof3/assets/schema/types.hpp>

namespace bof3 {

// The source selects a flag byte. Tests for IDs and progress accept full logical values.
struct ScenarioConditions {
    using Byte = u8;
    using Id = u32;
    using Predicate = bool (*)(Id, Id) noexcept;
    using BitTest = bool (*)(Byte, Byte) noexcept;

    [[nodiscard]] static constexpr bool Equal(Id record, Id current) noexcept { return record == current; }
    static constexpr u32 kBitIndexMask = 7u;
    [[nodiscard]] static constexpr bool BitIsSet(Byte value, Byte bit) noexcept {
        return ((static_cast<u32>(value) >> (bit & kBitIndexMask)) & 1u) != 0u;
    }

    Predicate scenario_equal = Equal;
    Predicate area_equal = Equal;
    Predicate state_equal = Equal;
    Predicate cell_type_equal = Equal;
    Predicate leader_equal = Equal;
    Predicate scenario_at_most = [](Id limit, Id scenario) noexcept { return scenario <= limit; };
    Predicate scenario_flag = [](Id record, Id flags) noexcept { return (record == 1) == ((flags & 1u) != 0); };
    BitTest scene_flag = BitIsSet;
    BitTest event_flag = BitIsSet;

    [[nodiscard]] constexpr bool Valid() const noexcept {
        return scenario_equal && area_equal && scene_flag && state_equal && cell_type_equal && scenario_flag &&
               leader_equal && event_flag && scenario_at_most;
    }
};

} // namespace bof3
