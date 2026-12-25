#include <engine/core/clock.hpp>

#include <algorithm>
#include <cmath>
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

FrameClock::FrameClock(TimePoint start, f64 max_dt_seconds) noexcept
    : m_last(start),
      m_max_dt((std::isfinite(max_dt_seconds) && max_dt_seconds > 0.0) ? max_dt_seconds : kDefaultMaxFrameDtSeconds) {}

f64 FrameClock::Tick(TimePoint now) noexcept {
    if (now <= m_last) {
        m_last = now;
        m_last_dt = 0.0;
        ++m_frame_count;
        return 0.0;
    }
    const f64 raw_dt = std::chrono::duration<f64>(now - m_last).count();
    m_last = now;
    const f64 clamped = (std::isfinite(raw_dt) && raw_dt > 0.0) ? std::min(raw_dt, m_max_dt) : 0.0;
    m_last_dt = clamped;
    m_total_seconds += clamped;
    ++m_frame_count;
    return clamped;
}

void FrameClock::Reset(TimePoint now) noexcept {
    m_last = now;
    m_last_dt = 0.0;
}

} // namespace core
