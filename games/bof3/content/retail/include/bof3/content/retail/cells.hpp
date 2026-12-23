#pragma once

#include <engine/base/scalars.hpp>

#include <array>
#include <cstddef>
#include <span>
#include <vector>

namespace bof3::retail {

using namespace core;

struct CellGrid {
    static constexpr usize kGridSideCells = 100;
    using Values = std::array<u8, kGridSideCells * kGridSideCells>;
    const Values values;
};

CellGrid ParseCells(std::span<const std::byte> bytes);
std::vector<std::byte> EncodeCells(const CellGrid& grid);

} // namespace bof3::retail
