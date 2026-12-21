#include <content/retail/sep.hpp>

#include "entries.hpp"

#include <doctest/doctest.h>

using namespace content::retail;
using namespace corpus;
using std::byte;

namespace {

void synthetic() {
    std::vector<byte> bytes{byte{'p'}, byte{'Q'}, byte{'E'}, byte{'S'},  byte{},     byte{},     byte{1}, byte{2},
                            byte{},    byte{48},  byte{7},   byte{0xa1}, byte{0x20}, byte{4},    byte{2}, byte{},
                            byte{},    byte{},    byte{4},   byte{},     byte{0xff}, byte{0x2f}, byte{}};
    auto package = parse_sep(bytes);
    auto seq = package.sequences.at(0);
    require(seq.id == 258 && seq.ticks_per_quarter == 48 && seq.microseconds_per_quarter == 500000,
            "SEQ timing or byte order");
    require(encode_sep(package) == bytes, "SEQ score bytes");
    for (auto offset : {0, 4, 15, 21}) {
        auto bad = bytes;
        bad[offset] ^= byte{1};
        reject([&] { parse_sep(bad); });
    }
    bytes.push_back(byte{});
    reject([&] { parse_sep(bytes); });
    seq.microseconds_per_quarter = 0x1000000;
    reject([&] { encode_sep({{seq}}); });
}

void retail(const Disc& bin) {
    std::size_t scores = 0;
    std::size_t bytes = 0;
    entries<SequencePackage>(bin, "sep", 119, [&](const SequencePackage& package) {
        scores += package.sequences.size();
        for (const auto& seq : package.sequences) bytes += seq.score.size();
    });
    require(scores == 476 && bytes == 1829401, "SEQ coverage");
}

} // namespace

TEST_CASE("sdk_content_retail_sep") {
    CHECK_NOTHROW(synthetic());
}

TEST_CASE("sdk_content_disc_retail_sep" * doctest::skip(corpus::directory() == nullptr)) {
    CHECK_NOTHROW(retail(corpus::disc()));
}
