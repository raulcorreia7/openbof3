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

namespace core::internal {

inline constexpr core::usize kCrc32TableSize = 256u;
inline constexpr core::usize kCrc32SliceCount = 8u;
inline constexpr core::usize kCrc32WordBytes = sizeof(core::u32);
inline constexpr core::u32 kCrc32ReflectedPoly = 0xEDB88320u;
inline constexpr core::u32 kCrc32ByteMask = 0xFFu;
inline constexpr unsigned kCrc32ShiftByte1 = 8u;
inline constexpr unsigned kCrc32ShiftByte2 = 16u;
inline constexpr unsigned kCrc32ShiftByte3 = 24u;
inline constexpr core::usize kCrc32Slice0 = 0u;
inline constexpr core::usize kCrc32Slice1 = 1u;
inline constexpr core::usize kCrc32Slice2 = 2u;
inline constexpr core::usize kCrc32Slice3 = 3u;
inline constexpr core::usize kCrc32Slice4 = 4u;
inline constexpr core::usize kCrc32Slice5 = 5u;
inline constexpr core::usize kCrc32Slice6 = 6u;
inline constexpr core::usize kCrc32Slice7 = 7u;

[[nodiscard]] consteval std::array<std::array<core::u32, kCrc32TableSize>, kCrc32SliceCount>
BuildCrc32Tables() noexcept {
    std::array<std::array<core::u32, kCrc32TableSize>, kCrc32SliceCount> tables{};
    for (core::usize i = 0u; i < kCrc32TableSize; ++i) {
        auto c = static_cast<core::u32>(i);
        for (unsigned bit = 0u; bit < static_cast<unsigned>(kBitsPerByte); ++bit) {
            c = (c & 1u) != 0u ? ((c >> 1u) ^ kCrc32ReflectedPoly) : (c >> 1u);
        }
        tables[0][i] = c;
    }
    for (core::usize s = 1u; s < kCrc32SliceCount; ++s) {
        for (core::usize i = 0u; i < kCrc32TableSize; ++i) {
            const core::u32 prev = tables[s - 1u][i];
            tables[s][i] = (prev >> kCrc32ShiftByte1) ^ tables[0][prev & kCrc32ByteMask];
        }
    }
    return tables;
}

inline constexpr std::array<std::array<core::u32, kCrc32TableSize>, kCrc32SliceCount> kCrc32Tables = BuildCrc32Tables();

} // namespace core::internal

namespace core {

// IEEE 802.3 CRC-32 (ZIP / PNG standard, slicing-by-8, zero external zlib dependency).
template <byte_like B, core::usize E>
[[nodiscard]] constexpr core::u32 Crc32Update(core::u32 previous_crc, std::span<B, E> bytes) noexcept {
    const auto& t = internal::kCrc32Tables;
    core::u32 crc = ~previous_crc;
    const B* data = bytes.data();
    core::usize remaining = bytes.size();
    core::usize offset = 0u;

    while (remaining >= internal::kCrc32SliceCount) {
        const core::u32 one = crc ^ LoadLe<core::u32>(data + offset);
        const core::u32 two = LoadLe<core::u32>(data + offset + internal::kCrc32WordBytes);
        crc = t[internal::kCrc32Slice7][one & internal::kCrc32ByteMask] ^
              t[internal::kCrc32Slice6][(one >> internal::kCrc32ShiftByte1) & internal::kCrc32ByteMask] ^
              t[internal::kCrc32Slice5][(one >> internal::kCrc32ShiftByte2) & internal::kCrc32ByteMask] ^
              t[internal::kCrc32Slice4][one >> internal::kCrc32ShiftByte3] ^
              t[internal::kCrc32Slice3][two & internal::kCrc32ByteMask] ^
              t[internal::kCrc32Slice2][(two >> internal::kCrc32ShiftByte1) & internal::kCrc32ByteMask] ^
              t[internal::kCrc32Slice1][(two >> internal::kCrc32ShiftByte2) & internal::kCrc32ByteMask] ^
              t[internal::kCrc32Slice0][two >> internal::kCrc32ShiftByte3];
        offset += internal::kCrc32SliceCount;
        remaining -= internal::kCrc32SliceCount;
    }

    while (remaining > 0u) {
        crc = t[internal::kCrc32Slice0][(crc ^ detail::Octet(data[offset])) & internal::kCrc32ByteMask] ^
              (crc >> internal::kCrc32ShiftByte1);
        ++offset;
        --remaining;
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
