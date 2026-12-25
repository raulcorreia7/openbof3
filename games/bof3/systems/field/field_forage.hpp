#pragma once

#include <bof3/assets/schema/types.hpp>

#include <cmath>

namespace bof3 {

// A field action winds up, tests the facing cell and waits for pickup messages.
struct FieldForage {
    enum class Phase : u8 { Swing, Recover };
    enum class Action : u8 { WindUp, Probe, Finish, Select, AwaitMessage };
    struct State {
        Phase phase{};
        u32 remaining{}, result{};
    };

    Action (*advance)(State) noexcept = [](State state) noexcept {
        if (state.phase == Phase::Swing) return state.remaining == 1 ? Action::Probe : Action::WindUp;
        if (!state.result) return Action::Finish;
        return state.result == 1 ? Action::Select : Action::AwaitMessage;
    };

    // Check the leading cell before either edge. A hit stops the sweep even
    // when the pickup failed because there was no free actor slot.
    static void Sweep(f64 x, f64 y, auto probe) {
        const f64 column = std::floor(x);
        const f64 row = std::floor(y);
        if (probe(column, row)) return;
        if (column != x && probe(column + 1, row)) return;
        if (row != y) probe(column, row + 1);
    }

    static constexpr u32 kCoinMinRoll = 13u;
    static constexpr u32 kCoinHighRoll = 15u;
    static constexpr u32 kCoinHighReward = 5u;

    // The bonus roll is consumed only for a nonzero reward in an eligible area.
    u32 (*coins)(u32) noexcept = [](u32 roll) noexcept {
        if (roll < kCoinMinRoll) return 0u;
        return roll < kCoinHighRoll ? 2u : kCoinHighReward;
    };
    u32 quantity{1};
    [[nodiscard]] bool Valid() const noexcept { return advance && coins; }
};

} // namespace bof3
