#pragma once

#include <engine/core/types.hpp>

namespace engine::core::detail {

using namespace engine::types;

[[nodiscard]] void* aligned_allocate(usize size, usize align) noexcept;
void aligned_free(void* ptr) noexcept;

[[nodiscard]] usize vm_page_size() noexcept;
[[nodiscard]] void* vm_reserve(usize size) noexcept;
[[nodiscard]] bool vm_commit(void* ptr, usize size) noexcept;
[[nodiscard]] bool vm_decommit(void* ptr, usize size) noexcept;
void vm_release(void* ptr, usize size) noexcept;

} // namespace engine::core::detail
