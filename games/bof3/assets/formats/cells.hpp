#pragma once

#include <engine/core/scalars.hpp>

#include <array>
#include <cstddef>
#include <span>
#include <vector>

namespace bof3::assets::formats {

using ::core::u8;
using ::core::usize;
struct CellGrid {
    static constexpr usize kGridSideCells = 100;
    using Values = std::array<u8, kGridSideCells * kGridSideCells>;
    const Values values;
};

CellGrid ParseCells(std::span<const std::byte> bytes);
std::vector<std::byte> EncodeCells(const CellGrid& grid);

} // namespace bof3::assets::formats
