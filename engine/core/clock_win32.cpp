#include <engine/core/clock.hpp>

namespace core {

namespace internal {
void RunAdaptiveSleepNs(i64 sleep_ns, i64 min_margin_ns, i64 init_margin_ns, i64 overshoot_pad_ns) noexcept;
} // namespace internal

void SleepPreciseNs(i64 sleep_ns) noexcept {
    constexpr i64 kMinMarginNs = 150'000;
    constexpr i64 kInitMarginNs = 500'000;
    constexpr i64 kOvershootPadNs = 100'000;
    internal::RunAdaptiveSleepNs(sleep_ns, kMinMarginNs, kInitMarginNs, kOvershootPadNs);
}

} // namespace core
