#include <engine/core/scalars.hpp>

#ifndef WIN32_LEAN_AND_MEAN
  #define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

namespace core::detail {

namespace {
constexpr u64 kBytesPerMibU64 = 1024u * 1024u;
} // namespace

u32 QueryHostCacheLineBytes() noexcept {
    return 64u;
}

u64 QueryHostRamMb() noexcept {
    MEMORYSTATUSEX status{};
    status.dwLength = sizeof(status);
    if (GlobalMemoryStatusEx(&status) != 0) {
        return static_cast<u64>(status.ullTotalPhys) / kBytesPerMibU64;
    }
    return 0u;
}

} // namespace core::detail
