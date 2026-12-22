#pragma once

#include <engine/base/scalars.hpp>

#include <array>
#include <cstddef>
#include <span>
#include <vector>

namespace bof3::retail {

using namespace core;

struct CellGrid {
    using Values = std::array<u8, 10000>;
    const Values values;
};

CellGrid parse_cells(std::span<const std::byte> bytes);
std::vector<std::byte> encode_cells(const CellGrid& grid);

} // namespace bof3::retail
