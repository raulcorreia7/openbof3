#pragma once

#include <foundation/base/scalars.hpp>

#include <cstddef>
#include <span>
#include <vector>

namespace content::retail {

using namespace foundation::scalars;

struct Sequence {
    u16 id, ticks_per_quarter;
    u32 microseconds_per_quarter;
    u8 beats, denominator_power;
    std::vector<std::byte> score;
};

struct SequencePackage {
    const std::vector<Sequence> sequences;
};

SequencePackage parse_sep(std::span<const std::byte> bytes);
std::vector<std::byte> encode_sep(const SequencePackage& package);

} // namespace content::retail
