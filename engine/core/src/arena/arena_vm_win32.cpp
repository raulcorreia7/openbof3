#include "arena_vm.hpp"

#ifdef _WIN32
  #ifndef WIN32_LEAN_AND_MEAN
    #define WIN32_LEAN_AND_MEAN
  #endif
  #include <malloc.h>
  #include <windows.h>

namespace engine::core::detail {

void* aligned_allocate(usize size, usize align) noexcept {
    return ::_aligned_malloc(size, align);
}

void aligned_free(void* ptr) noexcept {
    ::_aligned_free(ptr);
}

usize vm_page_size() noexcept {
    SYSTEM_INFO info{};
    ::GetSystemInfo(&info);
    return info.dwPageSize > 0 ? static_cast<usize>(info.dwPageSize) : usize{4096};
}

void* vm_reserve(usize size) noexcept {
    if (size == 0) return nullptr;
    return ::VirtualAlloc(nullptr, size, MEM_RESERVE, PAGE_NOACCESS);
}

bool vm_commit(void* ptr, usize size) noexcept {
    if (ptr == nullptr || size == 0) return false;
    return ::VirtualAlloc(ptr, size, MEM_COMMIT, PAGE_READWRITE) != nullptr;
}

bool vm_decommit(void* ptr, usize size) noexcept {
    if (ptr == nullptr || size == 0) return false;
    return ::VirtualFree(ptr, size, MEM_DECOMMIT) != 0;
}

void vm_release(void* ptr, usize) noexcept {
    if (ptr != nullptr) {
        (void)::VirtualFree(ptr, 0, MEM_RELEASE);
    }
}

} // namespace engine::core::detail
#endif
