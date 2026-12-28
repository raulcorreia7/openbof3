#include <engine/platform/os.hpp>

#include <cerrno>
#include <time.h> // NOLINT(modernize-deprecated-headers)

namespace platform::os {

bool SupportsPreciseSleep() noexcept {
    return true;
}

SleepMargins AdaptiveSleepMargins() noexcept {
    constexpr core::i64 kMinMarginNs = 100'000;
    constexpr core::i64 kInitMarginNs = 250'000;
    constexpr core::i64 kOvershootPadNs = 50'000;
    return {kMinMarginNs, kInitMarginNs, kOvershootPadNs};
}

void SleepBlockingNs(core::i64 sleep_ns) noexcept {
    if (sleep_ns <= 0) return;
    constexpr core::i64 kNsPerSec = 1'000'000'000;
    timespec deadline{};
    if (::clock_gettime(CLOCK_MONOTONIC, &deadline) != 0) return;
    const core::i64 total_ns = static_cast<core::i64>(deadline.tv_nsec) + (sleep_ns % kNsPerSec);
    deadline.tv_sec += static_cast<time_t>(sleep_ns / kNsPerSec + total_ns / kNsPerSec);
    deadline.tv_nsec = static_cast<long>(total_ns % kNsPerSec);
    while (::clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &deadline, nullptr) == EINTR) {
    }
}

} // namespace platform::os
