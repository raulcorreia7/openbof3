#pragma once

// Normative C++23 shorthand types contract (zero external dependencies).
// Scalar aliases and width invariants live in engine/base/scalars.hpp.
// Zero-dependency math types live in engine/base/math.hpp.

#include <engine/core/scalars.hpp>

#include <compare>
#include <expected>
#include <optional>
#include <span>
#include <type_traits>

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
    static constexpr u32 kGenerationShiftBits = 32u;
    static constexpr u64 kIndexMask = 0xFFFF'FFFFULL;

    u32 index = 0;
    u32 generation = 0;

    [[nodiscard]] constexpr bool Valid() const noexcept { return generation != 0; }
    [[nodiscard]] constexpr explicit operator bool() const noexcept { return Valid(); }
    [[nodiscard]] constexpr u64 Packed() const noexcept {
        return (static_cast<u64>(generation) << kGenerationShiftBits) | static_cast<u64>(index);
    }
    [[nodiscard]] static constexpr Handle Unpack(u64 bits) noexcept {
        return Handle{
            static_cast<u32>(bits & kIndexMask),
            static_cast<u32>(bits >> kGenerationShiftBits),
        };
    }
    constexpr auto operator<=>(const Handle&) const noexcept = default;
};

static_assert(sizeof(Handle<struct SampleTag>) == core::kExpected64BitBytes &&
              std::is_trivially_copyable_v<Handle<struct SampleTag>>);

namespace core {

using ::ByteSpan;
using ::Expected;
using ::Handle;
using ::MutByteSpan;
using ::MutSpan;
using ::Opt;
using ::Span;

} // namespace core
