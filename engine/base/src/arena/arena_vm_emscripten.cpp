#include "arena_vm.hpp"

#include <cstdlib>
#include <cstring>

namespace core::detail {

void* aligned_allocate(usize size, usize align) noexcept {
    void* ptr = nullptr;
    return ::posix_memalign(&ptr, align, size) == 0 ? ptr : nullptr;
}

void aligned_free(void* ptr) noexcept {
    std::free(ptr);
}

usize vm_page_size() noexcept {
    return usize{65536};
}

void* vm_reserve(usize size) noexcept {
    if (size == 0) return nullptr;
    return std::calloc(1, size);
}

bool vm_commit(void* ptr, usize size) noexcept {
    return ptr != nullptr && size > 0;
}

bool vm_decommit(void* ptr, usize size) noexcept {
    if (ptr == nullptr || size == 0) return false;
    std::memset(ptr, 0, size);
    return true;
}

void vm_release(void* ptr, usize /*size*/) noexcept {
    std::free(ptr);
}

} // namespace core::detail
