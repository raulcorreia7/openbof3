#include <content/retail/cells.hpp>
#include <foundation/base/scalars.hpp>

#include "entries.hpp"

#include <doctest/doctest.h>

using namespace content::retail;
using namespace corpus;

namespace {

void synthetic() {
    std::vector<std::byte> bytes(5000);
    for (foundation::scalars::u32 i = 0; i < 256; ++i) bytes[i] = static_cast<std::byte>(i);
    bytes.back() = std::byte{0xf2};
    const auto grid = parse_cells(bytes);
    require(grid.values[9998] == 2 && grid.values.back() == 15, "nibble order");
    require(encode_cells(grid) == bytes, "packed cell values");
    auto values = grid.values;
    values[1] = 8;
    bytes[0] = std::byte{0x80};
    require(encode_cells({values}) == bytes, "edit changed adjacent cells");
    values[1] = 16;
    reject([&] { encode_cells({values}); });
    reject([&] { parse_cells(std::span(bytes).first(4999)); });
    bytes.push_back(std::byte{});
    reject([&] { parse_cells(bytes); });
}

void retail(const Disc& bin) {
    entries<CellGrid>(bin, "area-cells", 191, [](const CellGrid&) {});
}

} // namespace

TEST_CASE("sdk_content_retail_cells") {
    CHECK_NOTHROW(synthetic());
}

TEST_CASE("sdk_content_disc_retail_cells" * doctest::skip(corpus::directory() == nullptr)) {
    CHECK_NOTHROW(retail(corpus::disc()));
}
