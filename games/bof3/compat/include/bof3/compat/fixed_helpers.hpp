#pragma once

#include <bof3/types.hpp>

namespace bof3::compat::detail {

constexpr i32 to_coord(u32 n) noexcept {
    return static_cast<i32>(n << 16u);
}
inline constexpr i32 coord_half = 0x8000;
constexpr i32 to_coord_half(u32 n) noexcept {
    return to_coord(n) + coord_half;
}
constexpr u32 fix_int_u(i32 v) noexcept {
    return static_cast<u32>(v) >> 16u;
}
constexpr bool flag_set(u64 flags, u32 bit) noexcept {
    return (flags & (u64{1} << bit)) != 0;
}
constexpr u32 udiff(i32 a, i32 b) noexcept {
    return static_cast<u32>(a - b);
}

} // namespace bof3::compat::detail
