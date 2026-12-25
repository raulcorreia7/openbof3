#pragma once

#include <engine/core/scalars.hpp>

#include <cstddef>
#include <span>
#include <vector>

namespace bof3::assets::formats {

using ::core::u8;
struct Cue {
    u8 alias_bank, program, tone, group, layers, voice;
    bool use_cue_volume;
};

struct CueTable {
    const std::vector<Cue> records;
};

CueTable ParseCues(std::span<const std::byte> bytes);
std::vector<std::byte> EncodeCues(const CueTable& table);

} // namespace bof3::assets::formats
