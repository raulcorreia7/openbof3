#pragma once

#include <engine/core/scalars.hpp>

namespace core::detail {

using namespace core;

[[nodiscard]] void* AlignedAllocate(usize size, usize align) noexcept;
void AlignedFree(void* ptr) noexcept;

[[nodiscard]] usize VmPageSize() noexcept;
[[nodiscard]] void* VmReserve(usize size) noexcept;
[[nodiscard]] bool VmCommit(void* ptr, usize size) noexcept;
[[nodiscard]] bool VmDecommit(void* ptr, usize size) noexcept;
void VmRelease(void* ptr, usize size) noexcept;

} // namespace core::detail
