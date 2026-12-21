#include <content/retail/area.hpp>
#include <foundation/base/scalars.hpp>

#include "entries.hpp"

#include <doctest/doctest.h>

using namespace corpus;
using namespace content::retail;
using std::byte;

namespace {

void synthetic() {
    std::vector<byte> bytes(105);
    bytes[0] = bytes[1] = byte{1};
    bytes[2] = byte{14};
    bytes[4] = byte{15};
    bytes[6] = byte{16};
    for (foundation::scalars::u32 i = 8; i < 20; i += 2) bytes[i] = byte{18};
    bytes[20] = byte{13};
    bytes[22] = byte{0xee};
    bytes[32] = byte{18};
    bytes[34] = byte{20};
    bytes[40] = byte{21};
    bytes[36] = byte{22};
    bytes[42] = byte{26};
    bytes[48] = byte{255};
    bytes[53] = bytes[58] = byte{0xca};
    bytes[63] = byte{3};
    bytes[67] = byte{9};
    bytes[74] = byte{1};
    bytes[75] = byte{0xff};
    bytes[90] = byte{3};
    bytes[94] = byte{2};
    bytes[99] = byte{0xab};
    bytes[104] = byte{0x41};
    auto map = parse_area(bytes);
    const auto& layout = map.layout();
    require(layout.tiles.at(0).corners[0] == -1, "signed height");
    require(layout.banks[0].rectangles.at(0).u == 3 && layout.banks[0].quads.at(0)[0].u == 9, "UV order");
    require(layout.cells.at(0).commands.at(0).operands.at(0) == 0xab000000, "opaque operand");
    require(encode_area(map) == bytes, "map padding changed");
    for (foundation::scalars::i32 pos : {0, 2, 4, 6, 20, 32, 36, 40, 42, 74, 76, 80, 84, 90, 94, 100}) {
        auto bad = bytes;
        bad[pos] = byte{33};
        reject([&] { parse_area(bad); });
    }
    reject([&] { parse_area(std::span(bytes).first(47)); });
    bytes.push_back(byte{});
    reject([&] { parse_area(bytes); });
}

void retail(const Disc& bin) {
    usize tiles = 0;
    entries<AreaMap>(bin, "area-map", 200, [&](const AreaMap& map) {
        const auto& layout = map.layout();
        require(layout.tiles.size() == layout.width * layout.height, "map dimensions");
        tiles += layout.tiles.size();
    });
    require(tiles == 1263531, "map tile coverage");
}

} // namespace

TEST_CASE("sdk_content_retail_area") {
    CHECK_NOTHROW(synthetic());
}

TEST_CASE("sdk_content_disc_retail_area" * doctest::skip(corpus::directory() == nullptr)) {
    CHECK_NOTHROW(retail(corpus::disc()));
}
