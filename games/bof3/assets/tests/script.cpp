#include <bof3/assets/formats/script.hpp>
#include <engine/core/scalars.hpp>

#include "entries.hpp"

#include <algorithm>
#include <doctest/doctest.h>

using namespace bof3::assets::formats;
using namespace corpus;
using std::byte;

namespace {

void Synthetic() {
    std::vector bytes{byte{8}, byte{},  byte{}, byte{},     byte{22}, byte{},  byte{},  byte{},  byte{6},
                      byte{},  byte{6}, byte{}, byte{14},   byte{},   byte{1}, byte{1}, byte{6}, byte{},
                      byte{2}, byte{},  byte{}, byte{0xfa}, byte{2},  byte{},  byte{},  byte{}};
    const auto scripts = ParseScript(bytes);
    const auto& first = scripts.Sections().front();
    Require(scripts.Sections().size() == 2 && first.slots.at(1) == 0, "section or alias");
    Require(first.records.size() == 2 && !first.records[1], "empty record");
    Require(first.records[0]->steps.at(0).delay == 6, "show step");
    Require(EncodeScript(scripts) == bytes, "aliased stream or padding changed");
    for (core::i32 pos : {0, 4, 8, 10, 12, 14, 17, 18, 22}) {
        auto bad = bytes;
        bad[pos] = byte{255};
        Reject([&] { ParseScript(bad); });
    }
    bytes[17] = byte{1};
    Require(EncodeScript(ParseScript(bytes)) == bytes, "one-past display reference");
    Reject([&] { ParseAnimation(std::span(bytes).subspan(14, 8)); });
    bytes[10] = byte{4};
    Reject([&] { ParseScript(bytes); });
}

void Retail(const Disc& bin) {
    usize sections = 0;
    usize records = 0;
    usize past = 0;
    usize empty = 0;
    auto inspect = [&](const ScriptTable& script) {
        for (const auto& section : script.Sections()) {
            ++sections;
            records += section.records.size();
            for (const auto& clip : section.records) {
                if (!clip) {
                    ++empty;
                    continue;
                }
                past += std::ranges::count_if(
                    clip->steps, [&](auto step) { return step.delay < 128 && step.target == clip->frames.size(); });
            }
        }
    };
    Entries<ScriptTable>(bin, "area-script", 200, inspect);
    Entries<ScriptTable>(bin, "battle-script", 42, inspect);
    Entries<ScriptTable>(bin, "bmagic-script", 40, inspect);
    Require(sections == 2546 && records == 15145, "script table coverage");
    Require(empty == 23 && past == 88, "empty or one-past records changed");
}

} // namespace

TEST_CASE("bof3_retail_script") {
    CHECK_NOTHROW(Synthetic());
}

TEST_CASE("bof3_retail_disc_script" * doctest::skip(corpus::Directory() == nullptr)) {
    CHECK_NOTHROW(Retail(corpus::OpenDisc()));
}
