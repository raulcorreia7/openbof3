#pragma once

#include <bof3/assets/import/disc_source.hpp>
#include <engine/core/bytes.hpp>

namespace bof3::assets::import {

// SLUS_004.22 stores ISO record starts followed by the audio track boundary.
// The byte offset includes the executable header (decomp include/sys/cd_format.h).
inline constexpr usize kDiscTableOffset = 0xec444;
[[nodiscard]] inline Opt<u32> DiscSector(ByteSpan executable, usize slot) {
    constexpr auto kTable = kDiscTableOffset;
    if (executable.size() < kTable || slot >= (executable.size() - kTable) / sizeof(u32)) return {};
    return core::ReadLe<u32>(executable, kTable + slot * sizeof(u32));
}

} // namespace bof3::assets::import
