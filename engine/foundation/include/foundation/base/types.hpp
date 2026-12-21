#pragma once

// Normative C++23 shorthand types contract for foundation::base.
// Zero OS or third-party headers; headers never pollute the global namespace.

#include <compare>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <limits>
#include <optional>
#include <span>
#include <type_traits>

namespace foundation::types {

// Fixed-width integers
using u8 = std::uint8_t;
using u16 = std::uint16_t;
using u32 = std::uint32_t;
using u64 = std::uint64_t;

using i8 = std::int8_t;
using i16 = std::int16_t;
using i32 = std::int32_t;
using i64 = std::int64_t;

// Floating point
using f32 = float;
using f64 = double;

// Pointer-sized integers and sizes
using usize = std::size_t;
using isize = std::ptrdiff_t;
using uptr = std::uintptr_t;
using iptr = std::intptr_t;

// Fixed-layout booleans for GPU buffers, wire formats, and C ABI
using b8 = std::uint8_t;
using b32 = std::uint32_t;

// Raw bytes and Unicode code units/codepoints (UTF-8 everywhere)
using byte = std::byte;
using c8 = char;
using c32 = char32_t;
using cstr = const char*;

// Non-owning contiguous spans (read-only by default)
template <class T> using Span = std::span<const T>;

template <class T> using MutSpan = std::span<T>;

using ByteSpan = Span<byte>;
using MutByteSpan = MutSpan<byte>;

// Value vocabulary aliases
template <class T> using Opt = std::optional<T>;

template <class T, class E> using Expected = std::expected<T, E>;

// Type-safe 64-bit generational handle (index + generation, zero raw pointer lifetime bugs)
template <class Tag> struct Handle {
    u32 index = 0;
    u32 generation = 0;

    [[nodiscard]] constexpr bool valid() const noexcept { return generation != 0; }
    [[nodiscard]] constexpr explicit operator bool() const noexcept { return valid(); }
    [[nodiscard]] constexpr u64 packed() const noexcept {
        return (static_cast<u64>(generation) << 32) | static_cast<u64>(index);
    }
    [[nodiscard]] static constexpr Handle unpack(u64 bits) noexcept {
        return Handle{
            static_cast<u32>(bits & 0xFFFF'FFFFULL),
            static_cast<u32>(bits >> 32),
        };
    }
    constexpr auto operator<=>(const Handle&) const noexcept = default;
};

// Compile-time ABI invariants
static_assert(sizeof(u8) == 1 && sizeof(i8) == 1);
static_assert(sizeof(u16) == 2 && sizeof(i16) == 2);
static_assert(sizeof(u32) == 4 && sizeof(i32) == 4);
static_assert(sizeof(u64) == 8 && sizeof(i64) == 8);
static_assert(sizeof(f32) == 4 && std::numeric_limits<f32>::is_iec559);
static_assert(sizeof(f64) == 8 && std::numeric_limits<f64>::is_iec559);
static_assert(sizeof(b8) == 1 && sizeof(b32) == 4);
static_assert(sizeof(byte) == 1 && sizeof(c8) == 1 && sizeof(c32) == 4);
static_assert(sizeof(Handle<struct SampleTag>) == 8 && std::is_trivially_copyable_v<Handle<struct SampleTag>>);

} // namespace foundation::types
