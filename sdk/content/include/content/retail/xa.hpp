#pragma once

#include <foundation/base/scalars.hpp>

#include <array>
#include <cstddef>
#include <span>
#include <vector>

namespace content::retail {

using namespace foundation::scalars;

// Extracted Mode 2 sector, starting after the sync and address fields.
struct XaSector {
    const u8 file, channel, submode, coding;
    const std::array<std::byte, 2328> data;
};

XaSector parse_xa(std::span<const std::byte> bytes);
std::vector<std::byte> encode_xa(const XaSector& sector);

} // namespace content::retail
