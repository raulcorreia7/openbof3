#include "vm.hpp"

#include <cstdlib>
#include <sys/mman.h>
#include <unistd.h>

namespace platform::memory {

void* Alloc(core::usize size, core::usize align) noexcept {
    void* ptr{};
    return ::posix_memalign(&ptr, align, size) == 0 ? ptr : nullptr;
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
    (void)::madvise(ptr, size, MADV_DONTNEED);
    return ::mprotect(ptr, size, PROT_NONE) == 0;
}

void ReleasePages(void* ptr, core::usize size) noexcept {
    if (ptr != nullptr && size > 0) {
        (void)::munmap(ptr, size);
    }
}

} // namespace platform::memory
