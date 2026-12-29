#include <engine/core/constants.hpp>
#include <engine/platform/os.hpp>

#include <sys/sysctl.h>

namespace platform::os {

namespace {
constexpr core::u64 kBytesPerMibU64 = 1024u * 1024u;
constexpr core::u32 kMinCacheLineBytes = 32u;
constexpr core::u32 kMaxCacheLineBytes = 256u;
constexpr core::u32 kDefaultCacheLineBytes = static_cast<core::u32>(core::kDestructiveInterferenceBytes);
} // namespace

core::u32 QueryHostCacheLineBytes() noexcept {
    core::u64 line_size = 0u;
    core::usize len = sizeof(line_size);
    if (::sysctlbyname("hw.cachelinesize", &line_size, &len, nullptr, 0) == 0 && line_size >= kMinCacheLineBytes &&
        line_size <= kMaxCacheLineBytes) {
        return static_cast<core::u32>(line_size);
    }
    return kDefaultCacheLineBytes;
}

core::u64 QueryHostRamMb() noexcept {
    core::u64 mem_bytes = 0u;
    core::usize len = sizeof(mem_bytes);
    if (::sysctlbyname("hw.memsize", &mem_bytes, &len, nullptr, 0) == 0) {
        return mem_bytes / kBytesPerMibU64;
    }
    return 0u;
}

} // namespace platform::os
