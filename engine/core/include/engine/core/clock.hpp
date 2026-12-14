#pragma once

#include <engine/core/types.hpp>

#include <chrono>
#include <cstdint>

namespace engine::core {

class FixedStepClock {
public:
    explicit FixedStepClock(std::chrono::nanoseconds step_duration);

    // Returns the number of whole steps and retains the time toward the next step.
    std::uint64_t advance(std::chrono::nanoseconds elapsed);

    [[nodiscard]] std::chrono::nanoseconds step_duration() const noexcept;
    [[nodiscard]] f64 step_seconds() const noexcept;
    [[nodiscard]] std::chrono::nanoseconds remainder() const noexcept;

private:
    std::chrono::nanoseconds step_duration_;
    std::chrono::nanoseconds remainder_{};
};

} // namespace engine::core
