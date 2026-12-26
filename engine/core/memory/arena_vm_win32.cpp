#include "vm.hpp"

#ifdef _WIN32
  #ifndef NOMINMAX
    #define NOMINMAX
  #endif
  #ifndef WIN32_LEAN_AND_MEAN
    #define WIN32_LEAN_AND_MEAN
  #endif
  #include <algorithm>
  #include <bit>
  #include <malloc.h>
  #include <windows.h>

namespace platform::memory {

void* Alloc(core::usize size, core::usize align) noexcept {
    const core::usize effective_align = std::bit_ceil(std::max<core::usize>(align, sizeof(void*)));
    const core::usize effective_size = std::max<core::usize>(size, core::usize{1});
    return ::_aligned_malloc(effective_size, effective_align);
}

void Free(void* ptr) noexcept {
    ::_aligned_free(ptr);
}

void Purge() noexcept {}

constexpr core::usize kDefaultWinPageBytes = 4096u;
constexpr core::usize kDefaultWinAllocGranularity = 65536u;

core::usize PageSize() noexcept {
    SYSTEM_INFO info{};
    ::GetSystemInfo(&info);
    return info.dwPageSize > 0 ? static_cast<core::usize>(info.dwPageSize) : kDefaultWinPageBytes;
}

void* ReservePages(core::usize size) noexcept {
    if (size == 0) return nullptr;
    SYSTEM_INFO info{};
    ::GetSystemInfo(&info);
    const core::usize gran = info.dwAllocationGranularity > 0 ? static_cast<core::usize>(info.dwAllocationGranularity)
                                                              : kDefaultWinAllocGranularity;
    const core::usize rem = size % gran;
    const core::usize aligned = rem == 0u ? size : (size + (gran - rem));
    return ::VirtualAlloc(nullptr, aligned, MEM_RESERVE, PAGE_NOACCESS);
}

bool CommitPages(void* ptr, core::usize size) noexcept {
    if (ptr == nullptr || size == 0) return false;
    return ::VirtualAlloc(ptr, size, MEM_COMMIT, PAGE_READWRITE) != nullptr;
}

bool DecommitPages(void* ptr, core::usize size) noexcept {
    if (ptr == nullptr || size == 0) return false;
    return ::VirtualFree(ptr, size, MEM_DECOMMIT) != 0;
}

void ReleasePages(void* ptr, core::usize) noexcept {
    if (ptr != nullptr) {
        (void)::VirtualFree(ptr, 0, MEM_RELEASE);
    }
}

} // namespace platform::memory
#endif
