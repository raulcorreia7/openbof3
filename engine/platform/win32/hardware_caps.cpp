#include <engine/platform/os.hpp>

#ifndef WIN32_LEAN_AND_MEAN
  #define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

namespace platform::os {

namespace {
constexpr core::u64 kBytesPerMibU64 = 1024u * 1024u;
constexpr core::u32 kDefaultCacheLineBytes = 64u;
} // namespace

core::u32 QueryHostCacheLineBytes() noexcept {
    return kDefaultCacheLineBytes;
}

core::u64 QueryHostRamMb() noexcept {
    MEMORYSTATUSEX status{};
    status.dwLength = sizeof(status);
    if (GlobalMemoryStatusEx(&status) != 0) {
        return static_cast<core::u64>(status.ullTotalPhys) / kBytesPerMibU64;
    }
    return 0u;
}

} // namespace platform::os
