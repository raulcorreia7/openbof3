#include <engine/platform/vm.hpp>

#include <algorithm>
#include <bit>
#include <cstdlib>
#include <cstring>

namespace platform::memory {

void* Alloc(core::usize size, core::usize align) noexcept {
    const core::usize effective_align = std::bit_ceil(std::max<core::usize>(align, sizeof(void*)));
    const core::usize effective_size = std::max<core::usize>(size, core::usize{1});
    void* ptr = nullptr;
    return ::posix_memalign(&ptr, effective_align, effective_size) == 0 ? ptr : nullptr;
}

void Free(void* ptr) noexcept {
    std::free(ptr);
}

void Purge() noexcept {}

constexpr core::usize kWebAsmPageBytes = 65536u;

core::usize PageSize() noexcept {
    return kWebAsmPageBytes;
}

void* ReservePages(core::usize size) noexcept {
    if (size == 0) return nullptr;
    return std::calloc(1, size);
}

bool CommitPages(void* ptr, core::usize size) noexcept {
    return ptr != nullptr && size > 0;
}

bool DecommitPages(void* ptr, core::usize size) noexcept {
    if (ptr == nullptr || size == 0) return false;
    std::memset(ptr, 0, size);
    return true;
}

void ReleasePages(void* ptr, core::usize /*size*/) noexcept {
    std::free(ptr);
}

} // namespace platform::memory
