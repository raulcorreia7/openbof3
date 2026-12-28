#pragma once

#include <engine/core/scalars.hpp>

namespace platform::memory {

[[nodiscard]] core::usize PageSize() noexcept;
[[nodiscard]] void* ReservePages(core::usize size) noexcept;
[[nodiscard]] bool CommitPages(void* ptr, core::usize size) noexcept;
[[nodiscard]] bool DecommitPages(void* ptr, core::usize size) noexcept;
void ReleasePages(void* ptr, core::usize size) noexcept;

[[nodiscard]] void* Alloc(core::usize size, core::usize align = alignof(std::max_align_t)) noexcept;
void Free(void* ptr) noexcept;
void Purge() noexcept;

} // namespace platform::memory
