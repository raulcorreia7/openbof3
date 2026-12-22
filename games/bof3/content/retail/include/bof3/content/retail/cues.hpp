#pragma once

#include <engine/base/scalars.hpp>

#include <cstddef>
#include <span>
#include <vector>

namespace bof3::retail {

using namespace core;

struct Cue {
    u8 alias_bank, program, tone, group, layers, voice;
    bool use_cue_volume;
};

struct CueTable {
    const std::vector<Cue> records;
};

CueTable ParseCues(std::span<const std::byte> bytes);
std::vector<std::byte> EncodeCues(const CueTable& table);

} // namespace bof3::retail
