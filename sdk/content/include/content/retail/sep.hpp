#pragma once

#include <engine/base/scalars.hpp>

#include <cstddef>
#include <span>
#include <vector>

namespace bof3::retail {

using namespace core;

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

} // namespace bof3::retail
