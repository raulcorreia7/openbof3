#pragma once

#include <engine/core/bytes.hpp>
#include <engine/core/scalars.hpp>

#include <cstddef>
#include <span>
#include <stdexcept>
#include <vector>

namespace bof3::assets::formats::wire {

using ::core::byte;
using ::core::u16;
using ::core::u32;
using ::core::u8;
using ::core::usize;
using Bytes = std::span<const std::byte>;
using Buffer = std::vector<std::byte>;

inline constexpr u32 kBitsPerByte = 8u;
inline constexpr u32 kBitsPerHalfword = 16u;

inline void Append(Buffer& out, Bytes bytes) {
    out.insert(out.end(), bytes.begin(), bytes.end());
}

inline u8 Octet(Bytes bytes, usize offset) {
    if (offset >= bytes.size()) throw std::runtime_error("truncated byte field");
    return std::to_integer<u8>(bytes[offset]);
}

inline u16 Read16(Bytes bytes, usize offset) {
    const auto value = ::core::ReadLe<u16>(bytes, offset);
    if (!value) throw std::runtime_error("truncated little-endian word");
    return *value;
}

inline u32 Read32(Bytes bytes, usize offset) {
    const auto value = ::core::ReadLe<u32>(bytes, offset);
    if (!value) throw std::runtime_error("truncated little-endian word");
    return *value;
}

inline void Put16(Buffer& out, u16 word) {
    ::core::AppendLe<u16>(out, word);
}

inline void Put32(Buffer& out, u32 word) {
    ::core::AppendLe<u32>(out, word);
}

} // namespace bof3::assets::formats::wire
