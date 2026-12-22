#pragma once

#include <engine/base/bytes.hpp>
#include <engine/base/scalars.hpp>

#include <concepts>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>

namespace core {

// 64-bit FNV-1a, matching the digests already stored by Port and Reborn.
inline constexpr core::u64 fnv1a64_offset_basis = 14695981039346656037ULL;
inline constexpr core::u64 fnv1a64_prime = 1099511628211ULL;

template <byte_like B, core::usize E>
[[nodiscard]] constexpr core::u64 fnv1a64_update(core::u64 hash, std::span<B, E> bytes) noexcept {
    for (const auto byte : bytes) {
        hash ^= detail::octet(byte);
        hash *= fnv1a64_prime;
    }
    return hash;
}

template <byte_like B, core::usize E> [[nodiscard]] constexpr core::u64 fnv1a64(std::span<B, E> bytes) noexcept {
    return fnv1a64_update(fnv1a64_offset_basis, bytes);
}

// Hashes 16-bit words as their little-endian bytes, independent of host byte order.
template <std::integral T, core::usize E>
    requires(sizeof(T) == 2)
[[nodiscard]] constexpr core::u64 fnv1a64_le16(std::span<const T, E> words) noexcept {
    core::u64 hash = fnv1a64_offset_basis;
    for (const T word : words) {
        const auto value = static_cast<core::u16>(word);
        hash ^= static_cast<core::u8>(value);
        hash *= fnv1a64_prime;
        hash ^= static_cast<core::u8>(value >> 8);
        hash *= fnv1a64_prime;
    }
    return hash;
}

[[nodiscard]] constexpr core::u64 fnv1a64_str(std::string_view text) noexcept {
    core::u64 hash = fnv1a64_offset_basis;
    for (const char ch : text) {
        hash ^= static_cast<core::u8>(ch);
        hash *= fnv1a64_prime;
    }
    return hash;
}

[[nodiscard]] constexpr core::u64 fnv1a64_mix_u64(core::u64 hash, core::u64 value) noexcept {
    for (unsigned i = 0; i < 8u; ++i) {
        hash ^= static_cast<core::u8>((value >> (i * 8u)) & 0xFFu);
        hash *= fnv1a64_prime;
    }
    return hash;
}

namespace detail {

[[nodiscard]] consteval std::array<core::u32, 256> make_crc32_table() noexcept {
    std::array<core::u32, 256> table{};
    for (core::u32 i = 0; i < 256u; ++i) {
        core::u32 c = i;
        for (unsigned bit = 0; bit < 8u; ++bit) {
            c = (c & 1u) != 0u ? ((c >> 1u) ^ 0xEDB88320u) : (c >> 1u);
        }
        table[i] = c;
    }
    return table;
}

inline constexpr std::array<core::u32, 256> crc32_table = make_crc32_table();

} // namespace detail

// IEEE 802.3 CRC-32 (ZIP / PNG / PK4 standard, zero external zlib dependency).
template <byte_like B, core::usize E>
[[nodiscard]] constexpr core::u32 crc32_update(core::u32 previous_crc, std::span<B, E> bytes) noexcept {
    core::u32 crc = ~previous_crc;
    for (const auto b : bytes) {
        crc = detail::crc32_table[(crc ^ detail::octet(b)) & 0xFFu] ^ (crc >> 8u);
    }
    return ~crc;
}

template <byte_like B, core::usize E> [[nodiscard]] constexpr core::u32 crc32(std::span<B, E> bytes) noexcept {
    return crc32_update(0u, bytes);
}

[[nodiscard]] constexpr core::u32 crc32_str(std::string_view text) noexcept {
    return crc32(std::span<const char>{text.data(), text.size()});
}

} // namespace core
