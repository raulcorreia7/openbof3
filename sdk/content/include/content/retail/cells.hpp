#pragma once

#include <foundation/base/scalars.hpp>

#include <array>
#include <cstddef>
#include <span>
#include <vector>

namespace content::retail {

using namespace foundation::scalars;

struct CellGrid {
    using Values = std::array<u8, 10000>;
    const Values values;
};

CellGrid parse_cells(std::span<const std::byte> bytes);
std::vector<std::byte> encode_cells(const CellGrid& grid);

} // namespace content::retail
