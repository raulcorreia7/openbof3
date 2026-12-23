#include "arena_vm.hpp"

#include <cstdlib>
#include <cstring>

namespace core::detail {

void* AlignedAllocate(usize size, usize align) noexcept {
    void* ptr = nullptr;
    return ::posix_memalign(&ptr, align, size) == 0 ? ptr : nullptr;
}

void AlignedFree(void* ptr) noexcept {
    std::free(ptr);
}

constexpr usize kWebAsmPageBytes = 65536u;

usize VmPageSize() noexcept {
    return kWebAsmPageBytes;
}

void* VmReserve(usize size) noexcept {
    if (size == 0) return nullptr;
    return std::calloc(1, size);
}

bool VmCommit(void* ptr, usize size) noexcept {
    return ptr != nullptr && size > 0;
}

bool VmDecommit(void* ptr, usize size) noexcept {
    if (ptr == nullptr || size == 0) return false;
    std::memset(ptr, 0, size);
    return true;
}

void VmRelease(void* ptr, usize /*size*/) noexcept {
    std::free(ptr);
}

} // namespace core::detail
