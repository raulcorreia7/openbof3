#pragma once

#include <engine/core/bytes.hpp>
#include <engine/core/scalars.hpp>

#include <concepts>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>

namespace core {

// 64-bit FNV-1a, matching the digests already stored by Port and Reborn.
inline constexpr core::u64 kFnv1a64OffsetBasis = 14695981039346656037ULL;
inline constexpr core::u64 kFnv1a64Prime = 1099511628211ULL;

template <byte_like B, core::usize E>
[[nodiscard]] constexpr core::u64 Fnv1a64Update(core::u64 hash, std::span<B, E> bytes) noexcept {
    for (const auto byte : bytes) {
        hash ^= detail::Octet(byte);
        hash *= kFnv1a64Prime;
    }
    return hash;
}

template <byte_like B, core::usize E> [[nodiscard]] constexpr core::u64 Fnv1a64(std::span<B, E> bytes) noexcept {
    return Fnv1a64Update(kFnv1a64OffsetBasis, bytes);
}

// Hashes 16-bit words as their little-endian bytes, independent of host byte order.
template <std::integral T, core::usize E>
    requires(sizeof(T) == 2)
[[nodiscard]] constexpr core::u64 Fnv1a64Le16(std::span<const T, E> words) noexcept {
    core::u64 hash = kFnv1a64OffsetBasis;
    for (const T word : words) {
        const auto value = static_cast<core::u16>(word);
        hash ^= static_cast<core::u8>(value);
        hash *= kFnv1a64Prime;
        hash ^= static_cast<core::u8>(value >> kBitsPerByte);
        hash *= kFnv1a64Prime;
    }
    return hash;
}

[[nodiscard]] constexpr core::u64 Fnv1a64Str(std::string_view text) noexcept {
    core::u64 hash = kFnv1a64OffsetBasis;
    for (const char ch : text) {
        hash ^= static_cast<core::u8>(ch);
        hash *= kFnv1a64Prime;
    }
    return hash;
}

[[nodiscard]] constexpr core::u64 Fnv1a64MixU64(core::u64 hash, core::u64 value) noexcept {
    constexpr unsigned kByteCount = sizeof(core::u64);
    constexpr core::u64 kByteMask = 0xFFu;
    for (unsigned i = 0; i < kByteCount; ++i) {
        hash ^= static_cast<core::u8>((value >> (i * static_cast<unsigned>(kBitsPerByte))) & kByteMask);
        hash *= kFnv1a64Prime;
    }
    return hash;
}

} // namespace core

namespace core::detail {

inline constexpr core::usize kCrc32TableSize = 256u;
inline constexpr core::u32 kCrc32ReflectedPoly = 0xEDB88320u;
inline constexpr core::u32 kCrc32ByteMask = 0xFFu;

[[nodiscard]] consteval std::array<core::u32, kCrc32TableSize> MakeCrc32Table() noexcept {
    std::array<core::u32, kCrc32TableSize> table{};
    for (core::usize i = 0; i < kCrc32TableSize; ++i) {
        auto c = static_cast<core::u32>(i);
        for (unsigned bit = 0; bit < static_cast<unsigned>(kBitsPerByte); ++bit) {
            c = (c & 1u) != 0u ? ((c >> 1u) ^ kCrc32ReflectedPoly) : (c >> 1u);
        }
        table[i] = c;
    }
    return table;
}

inline constexpr std::array<core::u32, kCrc32TableSize> kCrc32Table = MakeCrc32Table();

} // namespace core::detail

namespace core {

// IEEE 802.3 CRC-32 (ZIP / PNG / PK4 standard, zero external zlib dependency).
template <byte_like B, core::usize E>
[[nodiscard]] constexpr core::u32 Crc32Update(core::u32 previous_crc, std::span<B, E> bytes) noexcept {
    core::u32 crc = ~previous_crc;
    for (const auto b : bytes) {
        crc = detail::kCrc32Table[(crc ^ detail::Octet(b)) & detail::kCrc32ByteMask] ^
              (crc >> static_cast<unsigned>(kBitsPerByte));
    }
    return ~crc;
}

template <byte_like B, core::usize E> [[nodiscard]] constexpr core::u32 Crc32(std::span<B, E> bytes) noexcept {
    return Crc32Update(0u, bytes);
}

[[nodiscard]] constexpr core::u32 Crc32Str(std::string_view text) noexcept {
    return Crc32(std::span<const char>{text.data(), text.size()});
}

} // namespace core
