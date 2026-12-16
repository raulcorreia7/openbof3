#pragma once

#include <bof3/walk_step.hpp>

namespace bof3 {

// A walk and its terrain probe use the same facing-dependent duration.
// A high ledge slows the next attempt by one speed grade.
struct WalkVelocity {
    struct Plan {
        double dx, dy;
        unsigned ticks;
    };

    int retry_rise{128};
    Plan (*plan)(WalkStep::Rules, WalkStep::Facing, unsigned, bool, double, double) noexcept =
        [](WalkStep::Rules timing, WalkStep::Facing facing, unsigned rate, bool wide, double x, double y) noexcept {
            return Plan{x * rate, y * rate, timing.duration(facing, rate, wide)};
        };
    double (*rise)(int delta, unsigned ticks) noexcept = [](int delta, unsigned ticks) noexcept {
        return ticks ? static_cast<double>(delta) / ticks : 0.;
    };
    bool (*retry)(int delta, int threshold) noexcept = [](int delta, int threshold) noexcept {
        return delta >= threshold;
    };
    bool (*scroll)(bool leader, bool locked) noexcept = [](bool leader, bool locked) noexcept {
        return leader && !locked;
    };

    [[nodiscard]] bool valid() const noexcept { return plan && rise && retry && scroll; }
};

} // namespace bof3
