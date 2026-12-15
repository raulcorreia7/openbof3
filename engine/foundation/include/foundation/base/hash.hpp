#pragma once

#include <foundation/base/bytes.hpp>

#include <concepts>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>

namespace foundation::base {

// 64-bit FNV-1a, matching the digests already stored by Port and Reborn.
inline constexpr std::uint64_t fnv1a64_offset_basis = 14695981039346656037ULL;
inline constexpr std::uint64_t fnv1a64_prime = 1099511628211ULL;

template <byte_like B, std::size_t E>
[[nodiscard]] constexpr std::uint64_t fnv1a64_update(std::uint64_t hash, std::span<B, E> bytes) noexcept {
    for (const auto byte : bytes) {
        hash ^= detail::octet(byte);
        hash *= fnv1a64_prime;
    }
    return hash;
}

template <byte_like B, std::size_t E>
[[nodiscard]] constexpr std::uint64_t fnv1a64(std::span<B, E> bytes) noexcept {
    return fnv1a64_update(fnv1a64_offset_basis, bytes);
}

// Hashes 16-bit words as their little-endian bytes, independent of host byte order.
template <std::integral T, std::size_t E>
    requires(sizeof(T) == 2)
[[nodiscard]] constexpr std::uint64_t fnv1a64_le16(std::span<const T, E> words) noexcept {
    std::uint64_t hash = fnv1a64_offset_basis;
    for (const T word : words) {
        const auto value = static_cast<std::uint16_t>(word);
        hash ^= static_cast<std::uint8_t>(value);
        hash *= fnv1a64_prime;
        hash ^= static_cast<std::uint8_t>(value >> 8);
        hash *= fnv1a64_prime;
    }
    return hash;
}

[[nodiscard]] constexpr std::uint64_t fnv1a64_str(std::string_view text) noexcept {
    std::uint64_t hash = fnv1a64_offset_basis;
    for (const char ch : text) {
        hash ^= static_cast<std::uint8_t>(ch);
        hash *= fnv1a64_prime;
    }
    return hash;
}

[[nodiscard]] constexpr std::uint64_t fnv1a64_mix_u64(std::uint64_t hash, std::uint64_t value) noexcept {
    for (unsigned i = 0; i < 8u; ++i) {
        hash ^= static_cast<std::uint8_t>((value >> (i * 8u)) & 0xFFu);
        hash *= fnv1a64_prime;
    }
    return hash;
}

}
