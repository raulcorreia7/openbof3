#pragma once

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
    if (offset > bytes.size() || bytes.size() - offset < 2) throw std::runtime_error("truncated little-endian word");
    return std::to_integer<u32>(bytes[offset]) | (std::to_integer<u32>(bytes[offset + 1]) << kBitsPerByte);
}

inline u32 Read32(Bytes bytes, usize offset) {
    auto low = Read16(bytes, offset);
    return low | (u32{Read16(bytes, offset + 2)} << kBitsPerHalfword);
}

inline void Put16(Buffer& out, u16 word) {
    out.push_back(static_cast<std::byte>(word));
    out.push_back(static_cast<std::byte>(word >> kBitsPerByte));
}

inline void Put32(Buffer& out, u32 word) {
    Put16(out, static_cast<u16>(word));
    Put16(out, static_cast<u16>(word >> kBitsPerHalfword));
}

} // namespace bof3::assets::formats::wire
