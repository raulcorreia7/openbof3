#include <bof3/assets/formats/reserve.hpp>

#include "entries.hpp"

#include <doctest/doctest.h>

using namespace bof3::assets::formats;
using namespace corpus;

namespace {

void Synthetic() {
    std::vector<std::byte> bytes(5000);
    Input input{bytes, 0, 0x80032000};
    const auto& reserve = FindFormat("reserve");
    const auto& cells = FindFormat("area-cells");
    Require(reserve.probe(input) && !cells.probe(input), "zero reserve classified as grid");
    bytes.back() = std::byte{1};
    Require(!reserve.probe(input) && cells.probe(input), "grid classified as reserve");
    Reject([&] { reserve.Validate(input); });
}

void Retail(const Disc& bin) {
    usize bytes = 0;
    Entries<Reserve>(bin, "reserve", 53, [&](Reserve reserve) { bytes += reserve.size; });
    Require(bytes == 765896, "reserved extents");
}

} // namespace

TEST_CASE("bof3_retail_reserve") {
    CHECK_NOTHROW(Synthetic());
}

TEST_CASE("bof3_retail_disc_reserve" * doctest::skip(corpus::Directory() == nullptr)) {
    CHECK_NOTHROW(Retail(corpus::OpenDisc()));
}
