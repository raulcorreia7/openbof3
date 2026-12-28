#include <engine/core/clock.hpp>

#include <cerrno>
#include <time.h> // NOLINT(modernize-deprecated-headers)

namespace core {

namespace internal {
using BlockingSleepFn = void (*)(i64) noexcept;
[[nodiscard]] i64 SteadyClockNowNs() noexcept;
void RunAdaptiveSleepNs(i64 sleep_ns, i64 min_margin_ns, i64 init_margin_ns, i64 overshoot_pad_ns,
                        BlockingSleepFn blocking_sleep) noexcept;
} // namespace internal

namespace {

void SleepBlockingPosixNs(i64 sleep_ns) noexcept {
    if (sleep_ns <= 0) return;
    constexpr i64 kNsPerSec = 1'000'000'000;
#if defined(__linux__)
    const i64 abs_ns = internal::SteadyClockNowNs() + sleep_ns;
    timespec deadline{
        .tv_sec = static_cast<time_t>(abs_ns / kNsPerSec),
        .tv_nsec = static_cast<long>(abs_ns % kNsPerSec),
    };
    while (clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &deadline, nullptr) == EINTR) {
    }
#else
    timespec req{
        .tv_sec = static_cast<time_t>(sleep_ns / kNsPerSec),
        .tv_nsec = static_cast<long>(sleep_ns % kNsPerSec),
    };
    timespec rem{};
    while (nanosleep(&req, &rem) == -1 && errno == EINTR) {
        req = rem;
    }
#endif
}

} // namespace

void SleepPreciseNs(i64 sleep_ns) noexcept {
    if (sleep_ns <= 0) return;
    if (GetSleepPacingMode() == SleepPacingMode::OsBlocking) {
        SleepBlockingPosixNs(sleep_ns);
        return;
    }
    constexpr i64 kMinMarginNs = 100'000;
#if defined(__linux__)
    constexpr i64 kInitMarginNs = 250'000;
#else
    constexpr i64 kInitMarginNs = 500'000;
#endif
    constexpr i64 kOvershootPadNs = 50'000;
    internal::RunAdaptiveSleepNs(sleep_ns, kMinMarginNs, kInitMarginNs, kOvershootPadNs, &SleepBlockingPosixNs);
}

} // namespace core
