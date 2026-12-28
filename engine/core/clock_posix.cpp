#include <engine/core/clock.hpp>

namespace core {

namespace internal {
void RunAdaptiveSleepNs(i64 sleep_ns, i64 min_margin_ns, i64 init_margin_ns, i64 overshoot_pad_ns) noexcept;
} // namespace internal

void SleepPreciseNs(i64 sleep_ns) noexcept {
    constexpr i64 kMinMarginNs = 100'000;
#if defined(__linux__)
    constexpr i64 kInitMarginNs = 250'000;
#else
    constexpr i64 kInitMarginNs = 500'000;
#endif
    constexpr i64 kOvershootPadNs = 50'000;
    internal::RunAdaptiveSleepNs(sleep_ns, kMinMarginNs, kInitMarginNs, kOvershootPadNs);
}

} // namespace core
