#pragma once

#include <foundation/base/scalars.hpp>

#include <cstddef>
#include <span>
#include <vector>

namespace content::retail {

using namespace foundation::scalars;

struct Cue {
    u8 alias_bank, program, tone, group, layers, voice;
    bool use_cue_volume;
};

struct CueTable {
    const std::vector<Cue> records;
};

CueTable parse_cues(std::span<const std::byte> bytes);
std::vector<std::byte> encode_cues(const CueTable& table);

} // namespace content::retail
