#pragma once

#include <engine/core/types.hpp>

#include <array>
#include <concepts>
#include <utility>

namespace bof3 {

/// Safe bounds-checked offset-dispatch helper for state/step tables.
/// Replaces C pointer-decaying `SYS_DISPATCH_BYTE(arr + offset, idx)` patterns where
/// `arr + offset` decayed to a pointer and collapsed `sizeof(arr) / sizeof(arr[0])` to 1.
template <typename Fn, typename... Args>
    requires std::invocable<Fn, Args...>
constexpr bool DispatchByteFrom(core::Span<const Fn> table, usize offset, usize index, Args&&... args) {
    if (offset >= table.size()) return false;
    const usize resolved = offset + index;
    if (resolved < offset || resolved >= table.size()) return false;
    const Fn& fn = table[resolved];
    if (fn == nullptr) return false;
    fn(std::forward<Args>(args)...);
    return true;
}

template <typename Fn, usize N, typename... Args>
    requires std::invocable<Fn, Args...>
constexpr bool DispatchByteFrom(const std::array<Fn, N>& table, usize offset, usize index, Args&&... args) {
    return DispatchByteFrom(core::Span<const Fn>{table.data(), table.size()}, offset, index,
                            std::forward<Args>(args)...);
}

template <typename Fn, usize N, typename... Args>
    requires std::invocable<Fn, Args...>
constexpr bool DispatchByteFrom(const Fn (&table)[N], usize offset, usize index, Args&&... args) {
    return DispatchByteFrom(core::Span<const Fn>{table, N}, offset, index, std::forward<Args>(args)...);
}

} // namespace bof3
