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

static_assert(sizeof(u8) == 1 && sizeof(i8) == 1);
static_assert(sizeof(u16) == 2 && sizeof(i16) == 2);
static_assert(sizeof(u32) == 4 && sizeof(i32) == 4);
static_assert(sizeof(u64) == 8 && sizeof(i64) == 8);
static_assert(sizeof(f32) == 4 && std::numeric_limits<f32>::is_iec559);
static_assert(sizeof(f64) == 8 && std::numeric_limits<f64>::is_iec559);
static_assert(sizeof(b8) == 1 && sizeof(b32) == 4);
static_assert(sizeof(byte) == 1 && sizeof(c8) == 1 && sizeof(c32) == 4);

namespace core {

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

} // namespace core
