#pragma once

// Normative C++23 shorthand types contract for foundation::base.
// Scalar aliases and width invariants live in foundation/base/scalars.hpp.

#include <foundation/base/scalars.hpp>

#include <compare>
#include <expected>
#include <optional>
#include <span>
#include <type_traits>

namespace foundation::types {

using namespace foundation::scalars;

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

static_assert(sizeof(Handle<struct SampleTag>) == 8 && std::is_trivially_copyable_v<Handle<struct SampleTag>>);

} // namespace foundation::types
