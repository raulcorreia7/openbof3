#pragma once

#include <engine/core/memory/vm.hpp>

namespace core::detail {

using core::usize;

[[nodiscard]] inline void* AlignedAllocate(usize size, usize align) noexcept {
    return platform::memory::Alloc(size, align);
}

inline void AlignedFree(void* ptr) noexcept {
    platform::memory::Free(ptr);
}

[[nodiscard]] inline usize VmPageSize() noexcept {
    return platform::memory::PageSize();
}

[[nodiscard]] inline void* VmReserve(usize size) noexcept {
    return platform::memory::ReservePages(size);
}

[[nodiscard]] inline bool VmCommit(void* ptr, usize size) noexcept {
    return platform::memory::CommitPages(ptr, size);
}

[[nodiscard]] inline bool VmDecommit(void* ptr, usize size) noexcept {
    return platform::memory::DecommitPages(ptr, size);
}

inline void VmRelease(void* ptr, usize size) noexcept {
    platform::memory::ReleasePages(ptr, size);
}

} // namespace core::detail
