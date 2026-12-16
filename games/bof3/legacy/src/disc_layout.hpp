#pragma once

#include <bof3/legacy/retail_adapter.hpp>
#include <foundation/base/bytes.hpp>

namespace bof3::legacy {

// SLUS_004.22 stores ISO record starts followed by the audio track boundary.
// The byte offset includes the executable header (decomp include/sys/cd_format.h).
[[nodiscard]] inline Opt<u32> disc_sector(ByteSpan executable, usize slot) {
    constexpr usize table = 0xec444;
    if (executable.size() < table || slot >= (executable.size() - table) / sizeof(u32)) return {};
    return foundation::base::read_le<u32>(executable, table + slot * sizeof(u32));
}

} // namespace bof3::legacy
