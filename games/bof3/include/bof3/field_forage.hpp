#pragma once

#include <cmath>
#include <cstdint>

namespace bof3 {

// A field action winds up, tests the facing cell and waits for pickup messages.
struct FieldForage {
    enum class Phase : std::uint8_t { Swing, Recover };
    enum class Action : std::uint8_t { WindUp, Probe, Finish, Select, AwaitMessage };
    struct State {
        Phase phase;
        unsigned remaining, result;
    };

    Action (*advance)(State) noexcept = [](State state) noexcept {
        if (state.phase == Phase::Swing) return state.remaining == 1 ? Action::Probe : Action::WindUp;
        if (!state.result) return Action::Finish;
        return state.result == 1 ? Action::Select : Action::AwaitMessage;
    };

    // Check the leading cell before either edge. A hit stops the sweep even
    // when the pickup failed because there was no free actor slot.
    static void sweep(double x, double y, auto probe) {
        const double column = std::floor(x);
        const double row = std::floor(y);
        if (probe(column, row)) return;
        if (column != x && probe(column + 1, row)) return;
        if (row != y) probe(column, row + 1);
    }

    // The bonus roll is consumed only for a nonzero reward in an eligible area.
    unsigned (*coins)(unsigned) noexcept = [](unsigned roll) noexcept {
        if (roll < 13) return 0u;
        return roll < 15 ? 2u : 5u;
    };
    unsigned quantity{1};
    [[nodiscard]] bool valid() const noexcept { return advance && coins; }
};

} // namespace bof3
