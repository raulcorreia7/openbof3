#pragma once

#include <engine/core/scalars.hpp>
#include <engine/core/strings.hpp>

namespace platform::os {

struct SleepMargins {
    core::i64 min_margin_ns = 0;
    core::i64 init_margin_ns = 0;
    core::i64 overshoot_pad_ns = 0;
};

[[nodiscard]] core::u32 QueryHostCacheLineBytes() noexcept;
[[nodiscard]] core::u64 QueryHostRamMb() noexcept;
[[nodiscard]] core::Str ExecutableDir();
[[nodiscard]] bool SupportsPreciseSleep() noexcept;
[[nodiscard]] SleepMargins AdaptiveSleepMargins() noexcept;
void SleepBlockingNs(core::i64 sleep_ns) noexcept;

} // namespace platform::os
