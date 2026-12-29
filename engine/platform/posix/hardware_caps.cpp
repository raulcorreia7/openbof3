#include <engine/core/constants.hpp>
#include <engine/platform/os.hpp>

#include <unistd.h>
#include <utility>

namespace platform::os {

namespace {
constexpr core::u64 kBytesPerMibU64 = 1024u * 1024u;
constexpr core::u32 kMinCacheLineBytes = 32u;
constexpr core::u32 kMaxCacheLineBytes = 256u;
constexpr core::u32 kDefaultCacheLineBytes = static_cast<core::u32>(core::kDestructiveInterferenceBytes);
} // namespace

core::u32 QueryHostCacheLineBytes() noexcept {
#if defined(_SC_LEVEL1_DCACHE_LINESIZE)
    const long line_size = ::sysconf(_SC_LEVEL1_DCACHE_LINESIZE);
    if (std::cmp_greater_equal(line_size, kMinCacheLineBytes) && std::cmp_less_equal(line_size, kMaxCacheLineBytes)) {
        return static_cast<core::u32>(line_size);
    }
#endif
    return kDefaultCacheLineBytes;
}

core::u64 QueryHostRamMb() noexcept {
    const long pages = ::sysconf(_SC_PHYS_PAGES);
    const long page_size = ::sysconf(_SC_PAGESIZE);
    if (pages > 0 && page_size > 0) {
        return (static_cast<core::u64>(pages) * static_cast<core::u64>(page_size)) / kBytesPerMibU64;
    }
    return 0u;
}

} // namespace platform::os
