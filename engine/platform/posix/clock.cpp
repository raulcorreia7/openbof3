#include <engine/platform/os.hpp>

#include <cerrno>
#include <time.h> // NOLINT(modernize-deprecated-headers)

namespace platform::os {

bool SupportsPreciseSleep() noexcept {
    return true;
}

SleepMargins AdaptiveSleepMargins() noexcept {
    constexpr core::i64 kMinMarginNs = 100'000;
    constexpr core::i64 kInitMarginNs = 500'000;
    constexpr core::i64 kOvershootPadNs = 50'000;
    return {kMinMarginNs, kInitMarginNs, kOvershootPadNs};
}

void SleepBlockingNs(core::i64 sleep_ns) noexcept {
    if (sleep_ns <= 0) return;
    constexpr core::i64 kNsPerSec = 1'000'000'000;
    timespec req{
        .tv_sec = static_cast<time_t>(sleep_ns / kNsPerSec),
        .tv_nsec = static_cast<long>(sleep_ns % kNsPerSec),
    };
    timespec rem{};
    while (::nanosleep(&req, &rem) == -1 && errno == EINTR) {
        req = rem;
    }
}

} // namespace platform::os
