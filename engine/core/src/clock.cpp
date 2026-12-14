#include <engine/core/clock.hpp>

#include <stdexcept>

namespace engine::core {

FixedStepClock::FixedStepClock(std::chrono::nanoseconds step_duration) : step_duration_(step_duration) {
    if (step_duration <= std::chrono::nanoseconds::zero()) {
        throw std::invalid_argument("fixed step duration must be positive");
    }
}

std::uint64_t FixedStepClock::advance(std::chrono::nanoseconds elapsed) {
    if (elapsed < std::chrono::nanoseconds::zero()) {
        throw std::invalid_argument("elapsed time must be nonnegative");
    }

    const auto steps = static_cast<std::uint64_t>(elapsed / step_duration_);
    const auto partial = elapsed % step_duration_;
    const auto until_next_step = step_duration_ - remainder_;
    if (partial >= until_next_step) {
        remainder_ = partial - until_next_step;
        return steps + 1;
    }

    remainder_ += partial;
    return steps;
}

std::chrono::nanoseconds FixedStepClock::step_duration() const noexcept {
    return step_duration_;
}

f64 FixedStepClock::step_seconds() const noexcept {
    return std::chrono::duration<f64>(step_duration_).count();
}

std::chrono::nanoseconds FixedStepClock::remainder() const noexcept {
    return remainder_;
}

} // namespace engine::core
