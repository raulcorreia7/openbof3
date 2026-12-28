#include <engine/core/clock.hpp>
#include <engine/platform/os.hpp>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <stdexcept>
#include <thread>

namespace core {

namespace {

std::atomic<u8> g_sleep_pacing_mode{static_cast<u8>(SleepPacingMode::OsBlocking)};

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

void SetSleepPacingMode(SleepPacingMode mode) noexcept {
    g_sleep_pacing_mode.store(static_cast<u8>(mode), std::memory_order_release);
}

SleepPacingMode GetSleepPacingMode() noexcept {
    return static_cast<SleepPacingMode>(g_sleep_pacing_mode.load(std::memory_order_acquire));
}

namespace {

void RunAdaptiveSleepNs(i64 sleep_ns, i64 min_margin_ns, i64 init_margin_ns, i64 overshoot_pad_ns,
                        void (*blocking_sleep)(i64) noexcept) noexcept {
    if (sleep_ns <= 0) return;
    using Clock = std::chrono::steady_clock;
    constexpr i64 kMaxMarginNs = 2'000'000;
    constexpr i64 kEwmaPrevWeight = 7;
    constexpr i64 kEwmaDivisor = 8;

    thread_local i64 margin_ns = init_margin_ns;
    const auto start = Clock::now();
    const auto deadline = start + std::chrono::nanoseconds(sleep_ns);
    if (sleep_ns > margin_ns) {
        const i64 coarse_ns = sleep_ns - margin_ns;
        const auto target_wake = start + std::chrono::nanoseconds(coarse_ns);
        blocking_sleep(coarse_ns);
        const i64 overshoot = std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now() - target_wake).count();
        const i64 sample = std::clamp(overshoot + overshoot_pad_ns, min_margin_ns, kMaxMarginNs);
        margin_ns = (margin_ns * kEwmaPrevWeight + sample) / kEwmaDivisor;
    }
    SpinUntil(deadline);
}

} // namespace

void SleepPreciseNs(i64 sleep_ns) noexcept {
    if (sleep_ns <= 0 || !platform::os::SupportsPreciseSleep()) return;
    if (GetSleepPacingMode() == SleepPacingMode::OsBlocking) {
        platform::os::SleepBlockingNs(sleep_ns);
        return;
    }
    const platform::os::SleepMargins margins = platform::os::AdaptiveSleepMargins();
    RunAdaptiveSleepNs(sleep_ns, margins.min_margin_ns, margins.init_margin_ns, margins.overshoot_pad_ns,
                       &platform::os::SleepBlockingNs);
}

} // namespace core
