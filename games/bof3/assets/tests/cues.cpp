#include <bof3/assets/formats/cues.hpp>
#include <engine/core/scalars.hpp>

#include "entries.hpp"

#include <doctest/doctest.h>

using namespace bof3::assets::formats;
using namespace corpus;
using std::byte;

namespace {

void Synthetic() {
    std::vector bytes{byte{3}, byte{0x85}, byte{0xb2}, byte{0x51}};
    auto table = ParseCues(bytes);
    auto cue = table.records.at(0);
    Require(cue.program == 5 && cue.use_cue_volume && cue.tone == 11 && cue.group == 2 && cue.layers == 2 &&
                cue.voice == 17 && EncodeCues(table) == bytes,
            "cue fields");
    cue.tone = 16;
    Reject([&] { EncodeCues({{cue}}); });
    Reject([&] { ParseCues(std::vector<byte>(128)); });
    Reject([&] { ParseCues(std::span(bytes).first(3)); });
    for (core::i32 pos : {0, 3}) {
        auto bad = bytes;
        bad[pos] |= byte{128};
        Reject([&] { ParseCues(bad); });
    }
}

void Retail(const Disc& bin) {
    usize count = 0;
    Entries<CueTable>(bin, "cues", 904, [&](const CueTable& table) { count += table.records.size(); });
    Require(count == 8608, "cue coverage");
}

} // namespace

TEST_CASE("bof3_retail_cues") {
    CHECK_NOTHROW(Synthetic());
}

TEST_CASE("bof3_retail_disc_cues" * doctest::skip(corpus::Directory() == nullptr)) {
    CHECK_NOTHROW(Retail(corpus::OpenDisc()));
}
