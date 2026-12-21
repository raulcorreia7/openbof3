#include <content/retail/script.hpp>
#include <foundation/base/scalars.hpp>

#include "entries.hpp"

#include <algorithm>
#include <doctest/doctest.h>

using namespace content::retail;
using namespace corpus;
using std::byte;

namespace {

void synthetic() {
    std::vector bytes{byte{8}, byte{},  byte{}, byte{},     byte{22}, byte{},  byte{},  byte{},  byte{6},
                      byte{},  byte{6}, byte{}, byte{14},   byte{},   byte{1}, byte{1}, byte{6}, byte{},
                      byte{2}, byte{},  byte{}, byte{0xfa}, byte{2},  byte{},  byte{},  byte{}};
    const auto scripts = parse_script(bytes);
    const auto& first = scripts.sections().front();
    require(scripts.sections().size() == 2 && first.slots.at(1) == 0, "section or alias");
    require(first.records.size() == 2 && !first.records[1], "empty record");
    require(first.records[0]->steps.at(0).delay == 6, "show step");
    require(encode_script(scripts) == bytes, "aliased stream or padding changed");
    for (foundation::scalars::i32 pos : {0, 4, 8, 10, 12, 14, 17, 18, 22}) {
        auto bad = bytes;
        bad[pos] = byte{255};
        reject([&] { parse_script(bad); });
    }
    bytes[17] = byte{1};
    require(encode_script(parse_script(bytes)) == bytes, "one-past display reference");
    reject([&] { parse_animation(std::span(bytes).subspan(14, 8)); });
    bytes[10] = byte{4};
    reject([&] { parse_script(bytes); });
}

void retail(const Disc& bin) {
    usize sections = 0;
    usize records = 0;
    usize past = 0;
    usize empty = 0;
    auto inspect = [&](const ScriptTable& script) {
        for (const auto& section : script.sections()) {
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
    entries<ScriptTable>(bin, "area-script", 200, inspect);
    entries<ScriptTable>(bin, "battle-script", 42, inspect);
    entries<ScriptTable>(bin, "bmagic-script", 40, inspect);
    require(sections == 2546 && records == 15145, "script table coverage");
    require(empty == 23 && past == 88, "empty or one-past records changed");
}

} // namespace

TEST_CASE("sdk_content_retail_script") {
    CHECK_NOTHROW(synthetic());
}

TEST_CASE("sdk_content_disc_retail_script" * doctest::skip(corpus::directory() == nullptr)) {
    CHECK_NOTHROW(retail(corpus::disc()));
}
