#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace content::retail {

struct Sequence {
    std::uint16_t id, ticks_per_quarter;
    std::uint32_t microseconds_per_quarter;
    std::uint8_t beats, denominator_power;
    std::vector<std::byte> score;
};

struct SequencePackage {
    const std::vector<Sequence> sequences;
};

SequencePackage parse_sep(std::span<const std::byte> bytes);
std::vector<std::byte> encode_sep(const SequencePackage& package);

} // namespace content::retail
