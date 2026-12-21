#pragma once

#include <foundation/base/scalars.hpp>

#include <cstddef>
#include <span>
#include <stdexcept>
#include <vector>

namespace content::retail::wire {

using namespace foundation::scalars;

using Bytes = std::span<const std::byte>;
using Buffer = std::vector<std::byte>;

inline void append(Buffer& out, Bytes bytes) {
    out.insert(out.end(), bytes.begin(), bytes.end());
}

inline u8 octet(Bytes bytes, usize offset) {
    if (offset >= bytes.size()) throw std::runtime_error("truncated byte field");
    return std::to_integer<u8>(bytes[offset]);
}

inline u16 read16(Bytes bytes, usize offset) {
    if (offset > bytes.size() || bytes.size() - offset < 2) throw std::runtime_error("truncated little-endian word");
    return std::to_integer<u32>(bytes[offset]) | (std::to_integer<u32>(bytes[offset + 1]) << 8);
}

inline u32 read32(Bytes bytes, usize offset) {
    auto low = read16(bytes, offset);
    return low | (u32{read16(bytes, offset + 2)} << 16);
}

inline void put16(Buffer& out, u16 word) {
    out.push_back(static_cast<std::byte>(word));
    out.push_back(static_cast<std::byte>(word >> 8));
}

inline void put32(Buffer& out, u32 word) {
    put16(out, static_cast<u16>(word));
    put16(out, static_cast<u16>(word >> 16));
}

} // namespace content::retail::wire
