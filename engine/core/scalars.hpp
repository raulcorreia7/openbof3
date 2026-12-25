#pragma once

#include <cstddef>
#include <cstdint>
#include <limits>

using u8 = std::uint8_t;
using u16 = std::uint16_t;
using u32 = std::uint32_t;
using u64 = std::uint64_t;

using i8 = std::int8_t;
using i16 = std::int16_t;
using i32 = std::int32_t;
using i64 = std::int64_t;

using f32 = float;
using f64 = double;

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

namespace core {

inline constexpr usize kBitsPerByte = 8u;
inline constexpr usize kBytesPerKiB = 1024u;
inline constexpr usize kBytesPerMiB = kBytesPerKiB * kBytesPerKiB;
inline constexpr usize kBytesPerGiB = kBytesPerMiB * kBytesPerKiB;

inline constexpr usize kExpected32BitBytes = 4u;
inline constexpr usize kExpected64BitBytes = 8u;

using ::b32;
using ::b8;
using ::byte;
using ::c32;
using ::c8;
using ::cstr;
using ::f32;
using ::f64;
using ::i16;
using ::i32;
using ::i64;
using ::i8;
using ::iptr;
using ::isize;
using ::u16;
using ::u32;
using ::u64;
using ::u8;
using ::uptr;
using ::usize;

static_assert(sizeof(u8) == 1 && sizeof(i8) == 1);
static_assert(sizeof(u16) == 2 && sizeof(i16) == 2);
static_assert(sizeof(u32) == kExpected32BitBytes && sizeof(i32) == kExpected32BitBytes);
static_assert(sizeof(u64) == kExpected64BitBytes && sizeof(i64) == kExpected64BitBytes);
static_assert(sizeof(f32) == kExpected32BitBytes && std::numeric_limits<f32>::is_iec559);
static_assert(sizeof(f64) == kExpected64BitBytes && std::numeric_limits<f64>::is_iec559);
static_assert(sizeof(b8) == 1 && sizeof(b32) == kExpected32BitBytes);
static_assert(sizeof(byte) == 1 && sizeof(c8) == 1 && sizeof(c32) == kExpected32BitBytes);

} // namespace core
