#include <content/retail/cues.hpp>
#include <foundation/base/scalars.hpp>

#include "entries.hpp"

#include <doctest/doctest.h>

using namespace content::retail;
using namespace corpus;
using std::byte;

namespace {

void synthetic() {
    std::vector bytes{byte{3}, byte{0x85}, byte{0xb2}, byte{0x51}};
    auto table = parse_cues(bytes);
    auto cue = table.records.at(0);
    require(cue.program == 5 && cue.use_cue_volume && cue.tone == 11 && cue.group == 2 && cue.layers == 2 &&
                cue.voice == 17 && encode_cues(table) == bytes,
            "cue fields");
    cue.tone = 16;
    reject([&] { encode_cues({{cue}}); });
    reject([&] { parse_cues(std::vector<byte>(128)); });
    reject([&] { parse_cues(std::span(bytes).first(3)); });
    for (foundation::scalars::i32 pos : {0, 3}) {
        auto bad = bytes;
        bad[pos] |= byte{128};
        reject([&] { parse_cues(bad); });
    }
}

void retail(const Disc& bin) {
    usize count = 0;
    entries<CueTable>(bin, "cues", 904, [&](const CueTable& table) { count += table.records.size(); });
    require(count == 8608, "cue coverage");
}

} // namespace

TEST_CASE("sdk_content_retail_cues") {
    CHECK_NOTHROW(synthetic());
}

TEST_CASE("sdk_content_disc_retail_cues" * doctest::skip(corpus::directory() == nullptr)) {
    CHECK_NOTHROW(retail(corpus::disc()));
}
