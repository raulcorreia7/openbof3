#pragma once

#include <bof3/assets/schema/types.hpp>
#include <bof3/systems/field/walk_step.hpp>

namespace bof3 {

// A walk and its terrain probe use the same facing-dependent duration.
// A high ledge slows the next attempt by one speed grade.
struct WalkVelocity {
    struct Plan {
        f64 dx, dy;
        u32 ticks;
    };

    static constexpr i32 kDefaultRetryRise = 128;
    i32 retry_rise{kDefaultRetryRise};
    Plan (*plan)(WalkStep::Rules, WalkStep::Facing, u32, bool, f64, f64) noexcept =
        [](WalkStep::Rules timing, WalkStep::Facing facing, u32 rate, bool wide, f64 x, f64 y) noexcept {
            return Plan{x * rate, y * rate, timing.Duration(facing, rate, wide)};
        };
    f64 (*rise)(i32 delta, u32 ticks) noexcept = [](i32 delta, u32 ticks) noexcept {
        return ticks ? static_cast<f64>(delta) / ticks : 0.;
    };
    bool (*retry)(i32 delta, i32 threshold) noexcept = [](i32 delta, i32 threshold) noexcept {
        return delta >= threshold;
    };
    bool (*scroll)(bool leader, bool locked) noexcept = [](bool leader, bool locked) noexcept {
        return leader && !locked;
    };

    [[nodiscard]] bool Valid() const noexcept { return plan && rise && retry && scroll; }
};

} // namespace bof3
