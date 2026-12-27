#include <engine/core/scalars.hpp>

#ifndef WIN32_LEAN_AND_MEAN
  #define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

namespace core::detail {

namespace {
constexpr u64 kBytesPerMibU64 = 1024u * 1024u;
constexpr u32 kDefaultCacheLineBytes = 64u;
} // namespace

u32 QueryHostCacheLineBytes() noexcept {
    return kDefaultCacheLineBytes;
}

u64 QueryHostRamMb() noexcept {
    MEMORYSTATUSEX status{};
    status.dwLength = sizeof(status);
    if (GlobalMemoryStatusEx(&status) != 0) {
        return static_cast<u64>(status.ullTotalPhys) / kBytesPerMibU64;
    }
    return 0u;
}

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

void CoarseSleepPlatformNs(i64 coarse_ns) noexcept {
    if (coarse_ns <= 0) return;
    constexpr i64 kNsPer100Ns = 100;
    thread_local ThreadWaitableTimer timer{};
    if (timer.handle == nullptr) return;
    LARGE_INTEGER due{};
    due.QuadPart = -(coarse_ns / kNsPer100Ns);
    if (due.QuadPart < 0 && SetWaitableTimer(timer.handle, &due, 0, nullptr, nullptr, FALSE) != 0) {
        (void)WaitForSingleObject(timer.handle, INFINITE);
    }
}

} // namespace core::detail
