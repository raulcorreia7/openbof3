#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <stdexcept>
#include <vector>

namespace content::retail::wire {

using Bytes = std::span<const std::byte>;
using Buffer = std::vector<std::byte>;

inline void append(Buffer& out, Bytes bytes) {
    out.insert(out.end(), bytes.begin(), bytes.end());
}

inline std::uint8_t octet(Bytes bytes, std::size_t offset) {
    if (offset >= bytes.size()) throw std::runtime_error("truncated byte field");
    return std::to_integer<std::uint8_t>(bytes[offset]);
}

inline std::uint16_t u16(Bytes bytes, std::size_t offset) {
    if (offset > bytes.size() || bytes.size() - offset < 2) throw std::runtime_error("truncated little-endian word");
    return std::to_integer<unsigned>(bytes[offset]) | (std::to_integer<unsigned>(bytes[offset + 1]) << 8);
}

inline std::uint32_t u32(Bytes bytes, std::size_t offset) {
    auto low = u16(bytes, offset);
    return low | (std::uint32_t{u16(bytes, offset + 2)} << 16);
}

inline void put16(Buffer& out, std::uint16_t word) {
    out.push_back(static_cast<std::byte>(word));
    out.push_back(static_cast<std::byte>(word >> 8));
}

inline void put32(Buffer& out, std::uint32_t word) {
    put16(out, static_cast<std::uint16_t>(word));
    put16(out, static_cast<std::uint16_t>(word >> 16));
}

} // namespace content::retail::wire
