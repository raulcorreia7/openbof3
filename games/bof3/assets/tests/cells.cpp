#include <bof3/assets/formats/cells.hpp>
#include <engine/core/scalars.hpp>

#include "entries.hpp"

#include <doctest/doctest.h>

using namespace bof3::assets::formats;
using namespace corpus;

namespace {

void Synthetic() {
    std::vector<std::byte> bytes(5000);
    for (core::u32 i = 0; i < 256; ++i) bytes[i] = static_cast<std::byte>(i);
    bytes.back() = std::byte{0xf2};
    const auto grid = ParseCells(bytes);
    Require(grid.values[9998] == 2 && grid.values.back() == 15, "nibble order");
    Require(EncodeCells(grid) == bytes, "packed cell values");
    auto values = grid.values;
    values[1] = 8;
    bytes[0] = std::byte{0x80};
    Require(EncodeCells({values}) == bytes, "edit changed adjacent cells");
    values[1] = 16;
    Reject([&] { EncodeCells({values}); });
    Reject([&] { ParseCells(std::span(bytes).first(4999)); });
    bytes.push_back(std::byte{});
    Reject([&] { ParseCells(bytes); });
}

void Retail(const Disc& bin) {
    Entries<CellGrid>(bin, "area-cells", 191, [](const CellGrid&) {});
}

} // namespace

TEST_CASE("bof3_retail_cells") {
    CHECK_NOTHROW(Synthetic());
}

TEST_CASE("bof3_retail_disc_cells" * doctest::skip(corpus::Directory() == nullptr)) {
    CHECK_NOTHROW(Retail(corpus::OpenDisc()));
}
