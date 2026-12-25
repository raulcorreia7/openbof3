#pragma once

#include <engine/core/scalars.hpp>

#include <cstddef>
#include <span>
#include <vector>

namespace bof3::assets::formats {

using ::core::u16;
using ::core::u32;
using ::core::u8;
struct Sequence {
    u16 id, ticks_per_quarter;
    u32 microseconds_per_quarter;
    u8 beats, denominator_power;
    std::vector<std::byte> score;
};

struct SequencePackage {
    const std::vector<Sequence> sequences;
};

SequencePackage ParseSep(std::span<const std::byte> bytes);
std::vector<std::byte> EncodeSep(const SequencePackage& package);

} // namespace bof3::assets::formats
