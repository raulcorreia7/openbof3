#include <engine/core/scalars.hpp>

#if defined(__APPLE__)
  #include <sys/sysctl.h>
#else
  #include <unistd.h>
#endif

namespace core::detail {

namespace {
constexpr u64 kBytesPerMibU64 = 1024u * 1024u;
} // namespace

u32 QueryHostCacheLineBytes() noexcept {
#if defined(__APPLE__)
    u64 line_size = 0u;
    usize len = sizeof(line_size);
    if (sysctlbyname("hw.cachelinesize", &line_size, &len, nullptr, 0) == 0 && line_size >= 32u && line_size <= 256u) {
        return static_cast<u32>(line_size);
    }
  #if defined(__aarch64__) || defined(_M_ARM64)
    return 128u;
  #else
    return 64u;
  #endif
#elif defined(_SC_LEVEL1_DCACHE_LINESIZE)
    const long line_size = sysconf(_SC_LEVEL1_DCACHE_LINESIZE);
    if (line_size >= 32 && line_size <= 256) {
        return static_cast<u32>(line_size);
    }
    return 64u;
#else
    return 64u;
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

} // namespace core::detail
