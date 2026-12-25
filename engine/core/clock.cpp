#include <engine/core/clock.hpp>

#include <stdexcept>

namespace core {

FixedStepClock::FixedStepClock(std::chrono::nanoseconds step_duration) : m_step_duration(step_duration) {
    if (step_duration <= std::chrono::nanoseconds::zero()) {
        throw std::invalid_argument("fixed step duration must be positive");
    }
}

u64 FixedStepClock::Advance(std::chrono::nanoseconds elapsed) {
    if (elapsed < std::chrono::nanoseconds::zero()) {
        throw std::invalid_argument("elapsed time must be nonnegative");
    }

    const auto steps = static_cast<u64>(elapsed / m_step_duration);
    const auto partial = elapsed % m_step_duration;
    const auto until_next_step = m_step_duration - m_remainder;
    if (partial >= until_next_step) {
        m_remainder = partial - until_next_step;
        return steps + 1;
    }

    m_remainder += partial;
    return steps;
}

std::chrono::nanoseconds FixedStepClock::StepDuration() const noexcept {
    return m_step_duration;
}

f64 FixedStepClock::StepSeconds() const noexcept {
    return std::chrono::duration<f64>(m_step_duration).count();
}

std::chrono::nanoseconds FixedStepClock::Remainder() const noexcept {
    return m_remainder;
}

} // namespace core
