#include <engine/platform/vm.hpp>

#include <algorithm>
#include <bit>
#include <cstdlib>
#include <cstring>

namespace platform::memory {

void* Alloc(core::usize size, core::usize align) noexcept {
    const core::usize effective_align = std::bit_ceil(std::max<core::usize>(align, sizeof(void*)));
    const core::usize rem = size % effective_align;
    const core::usize padded = size == 0u ? effective_align : (rem == 0u ? size : size + (effective_align - rem));
    return std::aligned_alloc(effective_align, padded);
}

void Free(void* ptr) noexcept {
    std::free(ptr);
}

void Purge() noexcept {}

constexpr core::usize kDefaultStubPageBytes = core::usize{4} * core::kBytesPerKiB;

core::usize PageSize() noexcept {
    return kDefaultStubPageBytes;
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
