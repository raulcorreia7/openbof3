#pragma once

#include <engine/core/scalars.hpp>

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

// Monotonic wall-clock frame timer decoupled from simulation cadence ("Fix Your Timestep!").
// Clamps individual frame deltas to max_dt_seconds (default 0.25s) to prevent spiral-of-death.
class FrameClock {
public:
    using Clock = std::chrono::steady_clock;
    using TimePoint = Clock::time_point;

    static constexpr f64 kDefaultMaxFrameDtSeconds = 0.25;

    explicit FrameClock(TimePoint start = Clock::now(), f64 max_dt_seconds = kDefaultMaxFrameDtSeconds) noexcept;

    [[nodiscard]] f64 Tick(TimePoint now = Clock::now()) noexcept;
    void Reset(TimePoint now = Clock::now()) noexcept;

    [[nodiscard]] f64 LastDt() const noexcept { return m_last_dt; }
    [[nodiscard]] f64 TotalSeconds() const noexcept { return m_total_seconds; }
    [[nodiscard]] f64 MaxFrameDt() const noexcept { return m_max_dt; }
    [[nodiscard]] u64 FrameCount() const noexcept { return m_frame_count; }

private:
    TimePoint m_last;
    f64 m_max_dt = kDefaultMaxFrameDtSeconds;
    f64 m_last_dt = 0.0;
    f64 m_total_seconds = 0.0;
    u64 m_frame_count = 0u;
};

enum class SleepPacingMode : u8 {
    OsBlocking = 0u, // Pure OS-blocking deadline sleep (zero busy-spin; ideal for power-saving/handheld).
    LowLatency = 1u, // OS-blocking coarse sleep + adaptive EWMA spin-tail for sub-0.1ms desktop jitter.
};

void SetSleepPacingMode(SleepPacingMode mode) noexcept;
[[nodiscard]] SleepPacingMode GetSleepPacingMode() noexcept;

// Sleeps for approximately sleep_ns nanoseconds using OS monotonic/high-resolution timers.
// Defaults to pure OS-blocking sleep (zero busy-spin); LowLatency mode enables an adaptive spin-tail.
void SleepPreciseNs(i64 sleep_ns) noexcept;

inline void SleepPreciseUntil(std::chrono::steady_clock::time_point deadline) noexcept {
    const auto remaining =
        std::chrono::duration_cast<std::chrono::nanoseconds>(deadline - std::chrono::steady_clock::now());
    if (remaining.count() > 0) {
        SleepPreciseNs(remaining.count());
    }
}

} // namespace core
