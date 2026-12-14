#include "arena_vm.hpp"

#include <sys/mman.h>
#include <unistd.h>

namespace engine::core::detail {

usize vm_page_size() noexcept {
    const long page = ::sysconf(_SC_PAGESIZE);
    return page > 0 ? static_cast<usize>(page) : usize{4096};
}

void* vm_reserve(usize size) noexcept {
    if (size == 0) return nullptr;
    void* ptr = ::mmap(nullptr, size, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    return ptr == MAP_FAILED ? nullptr : ptr;
}

bool vm_commit(void* ptr, usize size) noexcept {
    if (ptr == nullptr || size == 0) return false;
    return ::mprotect(ptr, size, PROT_READ | PROT_WRITE) == 0;
}

bool vm_decommit(void* ptr, usize size) noexcept {
    if (ptr == nullptr || size == 0) return false;
    (void)::madvise(ptr, size, MADV_DONTNEED);
    return ::mprotect(ptr, size, PROT_NONE) == 0;
}

void vm_release(void* ptr, usize size) noexcept {
    if (ptr != nullptr && size > 0) {
        (void)::munmap(ptr, size);
    }
}

} // namespace engine::core::detail
