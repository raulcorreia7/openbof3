#include <bof3/assets/formats/sep.hpp>

#include "entries.hpp"

#include <doctest/doctest.h>

using namespace bof3::assets::formats;
using namespace corpus;
using std::byte;

namespace {

void Synthetic() {
    std::vector<byte> bytes{byte{'p'}, byte{'Q'}, byte{'E'}, byte{'S'},  byte{},     byte{},     byte{1}, byte{2},
                            byte{},    byte{48},  byte{7},   byte{0xa1}, byte{0x20}, byte{4},    byte{2}, byte{},
                            byte{},    byte{},    byte{4},   byte{},     byte{0xff}, byte{0x2f}, byte{}};
    auto package = ParseSep(bytes);
    auto seq = package.sequences.at(0);
    Require(seq.id == 258 && seq.ticks_per_quarter == 48 && seq.microseconds_per_quarter == 500000,
            "SEQ timing or byte order");
    Require(EncodeSep(package) == bytes, "SEQ score bytes");
    for (auto offset : {0, 4, 15, 21}) {
        auto bad = bytes;
        bad[offset] ^= byte{1};
        Reject([&] { ParseSep(bad); });
    }
    bytes.push_back(byte{});
    Reject([&] { ParseSep(bytes); });
    seq.microseconds_per_quarter = 0x1000000;
    Reject([&] { EncodeSep({{seq}}); });
}

void Retail(const Disc& bin) {
    usize scores = 0;
    usize bytes = 0;
    Entries<SequencePackage>(bin, "sep", 119, [&](const SequencePackage& package) {
        scores += package.sequences.size();
        for (const auto& seq : package.sequences) bytes += seq.score.size();
    });
    Require(scores == 476 && bytes == 1829401, "SEQ coverage");
}

} // namespace

TEST_CASE("bof3_retail_sep") {
    CHECK_NOTHROW(Synthetic());
}

TEST_CASE("bof3_retail_disc_sep" * doctest::skip(corpus::Directory() == nullptr)) {
    CHECK_NOTHROW(Retail(corpus::OpenDisc()));
}
