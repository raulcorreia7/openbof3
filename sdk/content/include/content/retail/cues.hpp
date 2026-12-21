#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace content::retail {

struct Cue {
    std::uint8_t alias_bank, program, tone, group, layers, voice;
    bool use_cue_volume;
};

struct CueTable {
    const std::vector<Cue> records;
};

CueTable parse_cues(std::span<const std::byte> bytes);
std::vector<std::byte> encode_cues(const CueTable& table);

} // namespace content::retail
