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

template <byte_like B, std::size_t E> [[nodiscard]] constexpr std::uint64_t fnv1a64(std::span<B, E> bytes) noexcept {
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

namespace detail {

[[nodiscard]] consteval std::array<std::uint32_t, 256> make_crc32_table() noexcept {
    std::array<std::uint32_t, 256> table{};
    for (std::uint32_t i = 0; i < 256u; ++i) {
        std::uint32_t c = i;
        for (unsigned bit = 0; bit < 8u; ++bit) {
            c = (c & 1u) != 0u ? ((c >> 1u) ^ 0xEDB88320u) : (c >> 1u);
        }
        table[i] = c;
    }
    return table;
}

inline constexpr std::array<std::uint32_t, 256> crc32_table = make_crc32_table();

} // namespace detail

// IEEE 802.3 CRC-32 (ZIP / PNG / PK4 standard, zero external zlib dependency).
template <byte_like B, std::size_t E>
[[nodiscard]] constexpr std::uint32_t crc32_update(std::uint32_t previous_crc, std::span<B, E> bytes) noexcept {
    std::uint32_t crc = ~previous_crc;
    for (const auto b : bytes) {
        crc = detail::crc32_table[(crc ^ detail::octet(b)) & 0xFFu] ^ (crc >> 8u);
    }
    return ~crc;
}

template <byte_like B, std::size_t E> [[nodiscard]] constexpr std::uint32_t crc32(std::span<B, E> bytes) noexcept {
    return crc32_update(0u, bytes);
}

[[nodiscard]] constexpr std::uint32_t crc32_str(std::string_view text) noexcept {
    return crc32(std::span<const char>{text.data(), text.size()});
}

} // namespace foundation::base
