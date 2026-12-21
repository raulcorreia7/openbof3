#pragma once

#include <bof3/legacy/disc_source.hpp>
#include <foundation/base/bytes.hpp>

namespace bof3::legacy {

// SLUS_004.22 stores ISO record starts followed by the audio track boundary.
// The byte offset includes the executable header (decomp include/sys/cd_format.h).
inline constexpr usize disc_table_offset = 0xec444;
[[nodiscard]] inline Opt<u32> disc_sector(ByteSpan executable, usize slot) {
    constexpr auto table = disc_table_offset;
    if (executable.size() < table || slot >= (executable.size() - table) / sizeof(u32)) return {};
    return foundation::base::read_le<u32>(executable, table + slot * sizeof(u32));
}

} // namespace bof3::legacy
