#include <engine/platform/os.hpp>

namespace platform::os {

bool SupportsPreciseSleep() noexcept {
    return false;
}

SleepMargins AdaptiveSleepMargins() noexcept {
    return {};
}

void SleepBlockingNs(core::i64 /*sleep_ns*/) noexcept {}

} // namespace platform::os
