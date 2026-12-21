#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace content::retail {

struct CellGrid {
    using Values = std::array<std::uint8_t, 10000>;
    const Values values;
};

CellGrid parse_cells(std::span<const std::byte> bytes);
std::vector<std::byte> encode_cells(const CellGrid& grid);

} // namespace content::retail
