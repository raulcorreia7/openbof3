#pragma once

#include <cstdint>

namespace bof3 {

// The source selects a flag byte. Tests for IDs and progress accept full logical values.
struct ScenarioConditions {
    using Byte = std::uint8_t;
    using Id = std::uint32_t;
    using Predicate = bool (*)(Id, Id) noexcept;
    using BitTest = bool (*)(Byte, Byte) noexcept;

    [[nodiscard]] static constexpr bool equal(Id record, Id current) noexcept { return record == current; }
    [[nodiscard]] static constexpr bool bit_is_set(Byte value, Byte bit) noexcept {
        return ((static_cast<unsigned>(value) >> (bit & 7u)) & 1u) != 0u;
    }

    Predicate scenario_equal = equal;
    Predicate area_equal = equal;
    Predicate state_equal = equal;
    Predicate cell_type_equal = equal;
    Predicate leader_equal = equal;
    Predicate scenario_at_most = [](Id limit, Id scenario) noexcept { return scenario <= limit; };
    Predicate scenario_flag = [](Id record, Id flags) noexcept { return (record == 1) == ((flags & 1u) != 0); };
    BitTest scene_flag = bit_is_set;
    BitTest event_flag = bit_is_set;

    [[nodiscard]] constexpr bool valid() const noexcept {
        return scenario_equal && area_equal && scene_flag && state_equal && cell_type_equal && scenario_flag &&
               leader_equal && event_flag && scenario_at_most;
    }
};

} // namespace bof3
