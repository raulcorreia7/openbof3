#include <content/retail/sprite.hpp>
#include <foundation/base/scalars.hpp>

#include "entries.hpp"
#include "sprite_fixture.hpp"

#include <doctest/doctest.h>

using namespace content::retail;
using namespace corpus;
using std::byte;

namespace {

void synthetic() {
    auto bytes = sprite_fixture();
    const auto sprite = parse_sprite(bytes);
    const auto& section = sprite.sections().front();
    require(section.records.size() == 1 && section.records[0].mirror == 1, "record prefix");
    require(section.palettes.at(0)[31] == 0x8000, "palette mask");
    require(section.animations.at(0).frames.at(0).at(0).x == -2, "signed offset");
    require(encode_sprite(sprite) == bytes, "image padding or opaque tail changed");
    for (foundation::scalars::i32 pos : {0, 4, 8, 12, 16, 20, 32, 100, 105, 106, 108}) {
        auto bad = bytes;
        bad[pos] = byte{255};
        reject([&] { parse_sprite(bad); });
    }
    auto alias = bytes;
    alias.insert(alias.begin() + 100, {byte{4}, byte{}});
    alias[102] = byte{4};
    alias[12] = byte{118};
    alias[119] = byte{1};
    auto shared = parse_sprite(alias);
    const auto& part = shared.sections().front();
    require(part.animation_slots.size() == 2 && part.animations.size() == 1, "alias");
    require(encode_sprite(shared) == alias, "shared clip offsets");
    bytes[24] = byte{2};
    reject([&] { parse_sprite(bytes); });
    reject([&] { parse_sprite(std::span(bytes).first(3)); });
}

void retail(const Disc& bin) {
    usize sections = 0;
    usize sheets = 0;
    usize animations = 0;
    usize frames = 0;
    usize records = 0;
    entries<SpriteData>(bin, "raw-sprite", 76, [&](const SpriteData& sprite) {
        for (const auto& section : sprite.sections()) {
            ++sections;
            sheets += section.sheets.size();
            animations += section.animations.size();
            records += section.records.size();
            for (const auto& clip : section.animations) frames += clip.frames.size();
        }
    });
    require(sections == 78 && sheets == 741, "sprite coverage");
    require(animations == 995 && frames == 8142 && records == 4382, "sprite record coverage");
}

} // namespace

TEST_CASE("sdk_content_retail_sprite") {
    CHECK_NOTHROW(synthetic());
}

TEST_CASE("sdk_content_disc_retail_sprite" * doctest::skip(corpus::directory() == nullptr)) {
    CHECK_NOTHROW(retail(corpus::disc()));
}
