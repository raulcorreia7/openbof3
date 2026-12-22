#pragma once

#include <engine/base/math.hpp>

#include <chrono>
#include <cstdint>

namespace core {

class FixedStepClock {
public:
    explicit FixedStepClock(std::chrono::nanoseconds step_duration);

    // Returns the number of whole steps and retains the time toward the next step.
    u64 Advance(std::chrono::nanoseconds elapsed);

    [[nodiscard]] std::chrono::nanoseconds StepDuration() const noexcept;
    [[nodiscard]] f64 StepSeconds() const noexcept;
    [[nodiscard]] std::chrono::nanoseconds Remainder() const noexcept;

private:
    std::chrono::nanoseconds m_step_duration;
    std::chrono::nanoseconds m_remainder{};
};

} // namespace core
