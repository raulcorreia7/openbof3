#pragma once

#include <bof3/types.hpp>

#include <cstring>
#include <type_traits>

namespace bof3::domain::state {

template <typename T> [[nodiscard]] inline T read_at(const u8* base, usize offset = 0u) noexcept {
    static_assert(std::is_trivially_copyable_v<T>);
    T value{};
    std::memcpy(static_cast<void*>(&value), static_cast<const void*>(base + offset), sizeof(T));
    return value;
}

template <typename T> inline void write_at(u8* base, usize offset, T value) noexcept {
    static_assert(std::is_trivially_copyable_v<T>);
    std::memcpy(static_cast<void*>(base + offset), static_cast<const void*>(&value), sizeof(T));
}

template <typename Fn> [[nodiscard]] inline Fn read_fn(const u8* ptr) noexcept {
    Fn fn = nullptr;
    std::memcpy(static_cast<void*>(&fn), static_cast<const void*>(ptr), sizeof(fn));
    return fn;
}

[[nodiscard]] constexpr i32 sign_extend_u8(u8 raw) noexcept {
    return (raw >= 0x80u) ? (static_cast<i32>(raw) - 256) : static_cast<i32>(raw);
}

[[nodiscard]] constexpr isize sign_extend_index(u8 raw) noexcept {
    return (raw >= 0x80u) ? (static_cast<isize>(raw) - 256) : static_cast<isize>(raw);
}

} // namespace bof3::domain::state
