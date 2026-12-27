#include <engine/core/clock.hpp>

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <thread>

namespace core::detail {
void CoarseSleepPlatformNs(i64 coarse_ns) noexcept;
} // namespace core::detail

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

#if defined(__EMSCRIPTEN__)
void SleepPreciseNs(i64 /*sleep_ns*/) noexcept {}
#else
namespace {

void SpinUntil(std::chrono::steady_clock::time_point deadline) noexcept {
    while (std::chrono::steady_clock::now() < deadline) {
  #if (defined(__x86_64__) || defined(__i386__)) && (defined(__GNUC__) || defined(__clang__))
        __builtin_ia32_pause();
  #elif defined(__aarch64__) && (defined(__GNUC__) || defined(__clang__))
        __asm__ volatile("yield" ::: "memory");
  #else
        std::this_thread::yield();
  #endif
    }
}

} // namespace

void SleepPreciseNs(i64 sleep_ns) noexcept {
    if (sleep_ns <= 0) return;
    using Clock = std::chrono::steady_clock;
  #if defined(_WIN32)
    constexpr i64 kMinMarginNs = 150'000;
    constexpr i64 kInitMarginNs = 500'000;
    constexpr i64 kOvershootPadNs = 100'000;
  #elif defined(__linux__)
    constexpr i64 kMinMarginNs = 100'000;
    constexpr i64 kInitMarginNs = 250'000;
    constexpr i64 kOvershootPadNs = 50'000;
  #else
    constexpr i64 kMinMarginNs = 100'000;
    constexpr i64 kInitMarginNs = 500'000;
    constexpr i64 kOvershootPadNs = 50'000;
  #endif
    constexpr i64 kMaxMarginNs = 2'000'000;
    constexpr i64 kEwmaPrevWeight = 7;
    constexpr i64 kEwmaDivisor = 8;

    thread_local i64 margin_ns = kInitMarginNs;
    const auto start = Clock::now();
    const auto deadline = start + std::chrono::nanoseconds(sleep_ns);
    if (sleep_ns > margin_ns) {
        const i64 coarse_ns = sleep_ns - margin_ns;
        const auto target_wake = start + std::chrono::nanoseconds(coarse_ns);
        detail::CoarseSleepPlatformNs(coarse_ns);
        const i64 overshoot = std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now() - target_wake).count();
        const i64 sample = std::clamp(overshoot + kOvershootPadNs, kMinMarginNs, kMaxMarginNs);
        margin_ns = (margin_ns * kEwmaPrevWeight + sample) / kEwmaDivisor;
    }
    SpinUntil(deadline);
}
#endif

} // namespace core
