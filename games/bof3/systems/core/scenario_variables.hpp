#pragma once

#include <bof3/assets/schema/types.hpp>

#include <cstddef>
#include <cstdint>
#include <limits>
#include <span>

namespace bof3 {

// The script runner determines the instruction length. A rule only decides
// the result for a variable, independent of how the script stores its operands.
struct ScenarioVariables {
    using Value = i32;
    using Slot = usize;
    bool (*equal)(Slot, Value, Value) noexcept = [](Slot, Value current, Value expected) noexcept {
        return current == expected;
    };
    Value (*assign)(Slot, Value, Value) noexcept = [](Slot, Value, Value next) noexcept { return next; };
    Value (*increment)(Slot, Value) noexcept = [](Slot, Value current) noexcept {
        return current == std::numeric_limits<Value>::max() ? current : current + 1;
    };

    [[nodiscard]] bool Matches(std::span<const Value> vars, Slot slot, Value expected) const noexcept {
        return slot < vars.size() && equal(slot, vars[slot], expected);
    }
    [[nodiscard]] bool Set(std::span<Value> vars, Slot slot, Value next) const noexcept {
        if (slot >= vars.size()) return false;
        vars[slot] = assign(slot, vars[slot], next);
        return true;
    }
    [[nodiscard]] bool Advance(std::span<Value> vars, Slot slot) const noexcept {
        if (slot >= vars.size()) return false;
        vars[slot] = increment(slot, vars[slot]);
        return true;
    }

    [[nodiscard]] bool Valid() const noexcept { return equal && assign && increment; }
};

} // namespace bof3
