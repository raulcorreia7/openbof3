#pragma once

#include <bof3/types.hpp>

#include <cstring>

namespace bof3::domain {

using StepCallback = void (*)();

inline constexpr usize kPrimSizeDrMode = 0x10u;
inline constexpr usize kPrimSizeTile = 0x14u;
inline constexpr usize kPrimSizeSprt = 0x18u;
inline constexpr usize kPrimSizePolyG3 = 0x20u;
inline constexpr usize kPrimSizePolyFt4 = 0x2Cu;
inline constexpr usize kPrimRgb0Offset = 0x08u;
inline constexpr usize kPrimRgb1Offset = 0x10u;
inline constexpr usize kPrimRgb2Offset = 0x18u;
inline constexpr usize kPrimX0Offset = 0x0Cu;
inline constexpr usize kPrimY0Offset = 0x0Eu;
inline constexpr i32 kQ12Shift = 12;
inline constexpr usize kPairOffsetBytes = 2u;
inline constexpr usize kBlueOffsetBytes = 2u;

template <typename T> inline T read_at(const u8* base, usize offset) noexcept {
    T value{};
    std::memcpy(static_cast<void*>(&value), static_cast<const void*>(base + offset), sizeof(T));
    return value;
}

template <typename T> inline void write_at(u8* base, usize offset, T value) noexcept {
    std::memcpy(static_cast<void*>(base + offset), static_cast<const void*>(&value), sizeof(T));
}

constexpr i32 fixed_mul_q12(i32 a, i32 b) noexcept {
    return (a * b) >> kQ12Shift;
}

inline void write_xy(u8* prim, usize offset, i16 x, i16 y) noexcept {
    write_at<i16>(prim, offset, x);
    write_at<i16>(prim, offset + kPairOffsetBytes, y);
}

inline void write_uv(u8* prim, usize offset, u8 u, u8 v) noexcept {
    prim[offset] = u;
    prim[offset + 1u] = v;
}

inline void write_rgb(u8* prim, usize offset, u8 r, u8 g, u8 b) noexcept {
    prim[offset] = r;
    prim[offset + 1u] = g;
    prim[offset + kBlueOffsetBytes] = b;
}

} // namespace bof3::domain
