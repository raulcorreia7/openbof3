#include <engine/platform/os.hpp>

#include <algorithm>

#ifndef WIN32_LEAN_AND_MEAN
  #define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

namespace platform::os {

namespace {

struct ThreadWaitableTimer {
    HANDLE handle = nullptr;

    ThreadWaitableTimer() noexcept {
        constexpr DWORD kHighResFlag = 0x00000002u;
        handle = CreateWaitableTimerExW(nullptr, nullptr, kHighResFlag, TIMER_ALL_ACCESS);
        if (handle == nullptr) {
            handle = CreateWaitableTimerW(nullptr, TRUE, nullptr);
        }
    }

    ~ThreadWaitableTimer() noexcept {
        if (handle != nullptr) {
            CloseHandle(handle);
        }
    }

    ThreadWaitableTimer(const ThreadWaitableTimer&) = delete;
    ThreadWaitableTimer& operator=(const ThreadWaitableTimer&) = delete;
};

} // namespace

bool SupportsPreciseSleep() noexcept {
    return true;
}

SleepMargins AdaptiveSleepMargins() noexcept {
    constexpr core::i64 kMinMarginNs = 150'000;
    constexpr core::i64 kInitMarginNs = 500'000;
    constexpr core::i64 kOvershootPadNs = 100'000;
    return {kMinMarginNs, kInitMarginNs, kOvershootPadNs};
}

void SleepBlockingNs(core::i64 sleep_ns) noexcept {
    if (sleep_ns <= 0) return;
    constexpr core::i64 kNsPer100Ns = 100;
    const core::i64 clamped_ns = std::max(sleep_ns, kNsPer100Ns);
    thread_local ThreadWaitableTimer timer{};
    if (timer.handle == nullptr) return;
    LARGE_INTEGER due{};
    due.QuadPart = -(clamped_ns / kNsPer100Ns);
    if (due.QuadPart < 0 && SetWaitableTimer(timer.handle, &due, 0, nullptr, nullptr, FALSE) != 0) {
        (void)WaitForSingleObject(timer.handle, INFINITE);
    }
}

} // namespace platform::os
