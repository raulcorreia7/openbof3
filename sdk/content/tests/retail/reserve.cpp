#include <content/retail/reserve.hpp>

#include "entries.hpp"

#include <doctest/doctest.h>

using namespace content::retail;
using namespace corpus;

namespace {

void synthetic() {
    std::vector<std::byte> bytes(5000);
    Input input{bytes, 0, 0x80032000};
    const auto& reserve = find_format("reserve");
    const auto& cells = find_format("area-cells");
    require(reserve.probe(input) && !cells.probe(input), "zero reserve classified as grid");
    bytes.back() = std::byte{1};
    require(!reserve.probe(input) && cells.probe(input), "grid classified as reserve");
    reject([&] { reserve.validate(input); });
}

void retail(const Disc& bin) {
    std::size_t bytes = 0;
    entries<Reserve>(bin, "reserve", 53, [&](Reserve reserve) { bytes += reserve.size; });
    require(bytes == 765896, "reserved extents");
}

} // namespace

TEST_CASE("sdk_content_retail_reserve") {
    CHECK_NOTHROW(synthetic());
}

TEST_CASE("sdk_content_disc_retail_reserve" * doctest::skip(corpus::directory() == nullptr)) {
    CHECK_NOTHROW(retail(corpus::disc()));
}
