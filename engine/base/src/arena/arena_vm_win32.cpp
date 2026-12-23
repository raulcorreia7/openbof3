#include "arena_vm.hpp"

#ifdef _WIN32
  #ifndef WIN32_LEAN_AND_MEAN
    #define WIN32_LEAN_AND_MEAN
  #endif
  #include <malloc.h>
  #include <windows.h>

namespace core::detail {

void* AlignedAllocate(usize size, usize align) noexcept {
    return ::_aligned_malloc(size, align);
}

void AlignedFree(void* ptr) noexcept {
    ::_AlignedFree(ptr);
}

constexpr usize kDefaultWinPageBytes = 4096u;

usize VmPageSize() noexcept {
    SYSTEM_INFO info{};
    ::GetSystemInfo(&info);
    return info.dwPageSize > 0 ? static_cast<usize>(info.dwPageSize) : kDefaultWinPageBytes;
}

void* VmReserve(usize size) noexcept {
    if (size == 0) return nullptr;
    return ::VirtualAlloc(nullptr, size, MEM_RESERVE, PAGE_NOACCESS);
}

bool VmCommit(void* ptr, usize size) noexcept {
    if (ptr == nullptr || size == 0) return false;
    return ::VirtualAlloc(ptr, size, MEM_COMMIT, PAGE_READWRITE) != nullptr;
}

bool VmDecommit(void* ptr, usize size) noexcept {
    if (ptr == nullptr || size == 0) return false;
    return ::VirtualFree(ptr, size, MEM_DECOMMIT) != 0;
}

void VmRelease(void* ptr, usize) noexcept {
    if (ptr != nullptr) {
        (void)::VirtualFree(ptr, 0, MEM_RELEASE);
    }
}

} // namespace core::detail
#endif
