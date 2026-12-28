#include <engine/core/clock.hpp>

#include <algorithm>

namespace core::detail {
void CoarseSleepPlatformNs(i64 coarse_ns) noexcept;
} // namespace core::detail

namespace core {

namespace internal {
using BlockingSleepFn = void (*)(i64) noexcept;
void RunAdaptiveSleepNs(i64 sleep_ns, i64 min_margin_ns, i64 init_margin_ns, i64 overshoot_pad_ns,
                        BlockingSleepFn blocking_sleep) noexcept;
} // namespace internal

namespace {

void SleepBlockingWin32Ns(i64 sleep_ns) noexcept {
    if (sleep_ns <= 0) return;
    constexpr i64 kNsPer100Ns = 100;
    // Delegate to the Win32 high-resolution waitable timer adapter (zero busy-spin).
    detail::CoarseSleepPlatformNs(std::max(sleep_ns, kNsPer100Ns));
}

} // namespace

void SleepPreciseNs(i64 sleep_ns) noexcept {
    if (sleep_ns <= 0) return;
    if (GetSleepPacingMode() == SleepPacingMode::OsBlocking) {
        SleepBlockingWin32Ns(sleep_ns);
        return;
    }
    constexpr i64 kMinMarginNs = 150'000;
    constexpr i64 kInitMarginNs = 500'000;
    constexpr i64 kOvershootPadNs = 100'000;
    internal::RunAdaptiveSleepNs(sleep_ns, kMinMarginNs, kInitMarginNs, kOvershootPadNs, &SleepBlockingWin32Ns);
}

} // namespace core
