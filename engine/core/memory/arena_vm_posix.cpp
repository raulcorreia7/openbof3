#include "vm.hpp"

#include <algorithm>
#include <bit>
#include <cstdlib>
#include <sys/mman.h>
#include <unistd.h>

namespace platform::memory {

void* Alloc(core::usize size, core::usize align) noexcept {
    const core::usize effective_align = std::bit_ceil(std::max<core::usize>(align, sizeof(void*)));
    const core::usize effective_size = std::max<core::usize>(size, core::usize{1});
    void* ptr{};
    return ::posix_memalign(&ptr, effective_align, effective_size) == 0 ? ptr : nullptr;
}

void Free(void* ptr) noexcept {
    std::free(ptr);
}

void Purge() noexcept {}

core::usize PageSize() noexcept {
    constexpr core::usize kDefaultPosixPageBytes = core::usize{4} * core::kBytesPerKiB;
    const long page = ::sysconf(_SC_PAGESIZE);
    return page > 0 ? static_cast<core::usize>(page) : kDefaultPosixPageBytes;
}

void* ReservePages(core::usize size) noexcept {
    if (size == 0) return nullptr;
    void* ptr = ::mmap(nullptr, size, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    return ptr == MAP_FAILED ? nullptr : ptr;
}

bool CommitPages(void* ptr, core::usize size) noexcept {
    if (ptr == nullptr || size == 0) return false;
    return ::mprotect(ptr, size, PROT_READ | PROT_WRITE) == 0;
}

bool DecommitPages(void* ptr, core::usize size) noexcept {
    if (ptr == nullptr || size == 0) return false;
    // Atomic MAP_FIXED anonymous PROT_NONE remap releases physical pages portably across Linux/macOS/BSD/iOS/Android.
    return ::mmap(ptr, size, PROT_NONE, MAP_FIXED | MAP_PRIVATE | MAP_ANONYMOUS, -1, 0) != MAP_FAILED;
}

void ReleasePages(void* ptr, core::usize size) noexcept {
    if (ptr != nullptr && size > 0) {
        (void)::munmap(ptr, size);
    }
}

} // namespace platform::memory
