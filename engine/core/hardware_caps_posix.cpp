#include <engine/core/scalars.hpp>

#include <cerrno>
#include <time.h> // NOLINT(modernize-deprecated-headers)
#include <utility>

#if defined(__APPLE__)
  #include <sys/sysctl.h>
#else
  #include <unistd.h>
#endif

namespace core::detail {

namespace {
constexpr u64 kBytesPerMibU64 = 1024u * 1024u;
constexpr u32 kMinCacheLineBytes = 32u;
constexpr u32 kMaxCacheLineBytes = 256u;
constexpr u32 kDefaultCacheLineBytes = 64u;
#if defined(__APPLE__) && (defined(__aarch64__) || defined(_M_ARM64))
constexpr u32 kArm64DefaultCacheLineBytes = 128u;
#endif
} // namespace

u32 QueryHostCacheLineBytes() noexcept {
#if defined(__APPLE__)
    u64 line_size = 0u;
    usize len = sizeof(line_size);
    if (sysctlbyname("hw.cachelinesize", &line_size, &len, nullptr, 0) == 0 && line_size >= kMinCacheLineBytes &&
        line_size <= kMaxCacheLineBytes) {
        return static_cast<u32>(line_size);
    }
  #if defined(__aarch64__) || defined(_M_ARM64)
    return kArm64DefaultCacheLineBytes;
  #else
    return kDefaultCacheLineBytes;
  #endif
#elif defined(_SC_LEVEL1_DCACHE_LINESIZE)
    const long line_size = sysconf(_SC_LEVEL1_DCACHE_LINESIZE);
    if (std::cmp_greater_equal(line_size, kMinCacheLineBytes) && std::cmp_less_equal(line_size, kMaxCacheLineBytes)) {
        return static_cast<u32>(line_size);
    }
    return kDefaultCacheLineBytes;
#else
    return kDefaultCacheLineBytes;
#endif
}

u64 QueryHostRamMb() noexcept {
#if defined(__APPLE__)
    u64 mem_bytes = 0u;
    usize len = sizeof(mem_bytes);
    if (sysctlbyname("hw.memsize", &mem_bytes, &len, nullptr, 0) == 0) {
        return mem_bytes / kBytesPerMibU64;
    }
    return 0u;
#else
    const long pages = sysconf(_SC_PHYS_PAGES);
    const long page_size = sysconf(_SC_PAGESIZE);
    if (pages > 0 && page_size > 0) {
        return (static_cast<u64>(pages) * static_cast<u64>(page_size)) / kBytesPerMibU64;
    }
    return 0u;
#endif
}

void CoarseSleepPlatformNs(i64 coarse_ns) noexcept {
    if (coarse_ns <= 0) return;
    constexpr i64 kNsPerSec = 1'000'000'000;
    timespec req{
        .tv_sec = static_cast<time_t>(coarse_ns / kNsPerSec),
        .tv_nsec = static_cast<long>(coarse_ns % kNsPerSec),
    };
    timespec rem{};
#if defined(__linux__)
    while (clock_nanosleep(CLOCK_MONOTONIC, 0, &req, &rem) == EINTR) {
        req = rem;
    }
#else
    while (nanosleep(&req, &rem) == -1 && errno == EINTR) {
        req = rem;
    }
#endif
}

} // namespace core::detail
