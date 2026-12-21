#include <content/retail/packed_sprite.hpp>
#include <foundation/base/scalars.hpp>

#include "entries.hpp"
#include "sprite_fixture.hpp"

#include <doctest/doctest.h>

using namespace content::retail;
using namespace corpus;
using std::byte;

namespace {

void synthetic() {
    auto raw = sprite_fixture();
    std::vector packed{byte{125}, byte{0}, byte{0}, byte{0}, byte{255}, byte{255}, byte{16}, byte{21}};
    packed.insert(packed.end(), raw.begin(), raw.begin() + 37);
    // Copy 62 zeros from distance one, then the remaining 26 literals.
    packed.insert(packed.end(), {byte{0xef}, byte{255}, byte{44}, byte{16}, byte{10}});
    packed.insert(packed.end(), raw.begin() + 99, raw.end());
    packed.insert(packed.end(), {byte{255}, byte{0xad}});
    auto sprite = parse_packed_sprite(packed);
    require(sprite.runs().size() == 3 && sprite.runs()[1].distance == 1, "overlap");
    require(encode_sprite(sprite.sprite()) == raw, "expanded sprite");
    require(encode_packed_sprite(sprite) == packed, "original run controls or tail changed");
    for (foundation::scalars::i32 pos : {0, 4, 6, 7, 45, 46, 47, 49}) {
        auto bad = packed;
        bad[pos] = byte{};
        reject([&] { parse_packed_sprite(bad); });
    }
    for (usize i = 0; i + 1 < packed.size(); ++i) reject([&] { parse_packed_sprite(std::span(packed).first(i)); });
}

void retail(const Disc& bin) {
    usize slots = 0;
    usize clips = 0;
    entries<PackedSprite>(bin, "packed-sprite", 65, [&](const PackedSprite& packed) {
        require(packed.sprite().sections().size() == 3, "missing sprite sections");
        for (const auto& section : packed.sprite().sections()) {
            slots += section.animation_slots.size();
            clips += section.animations.size();
        }
    });
    require(slots == 6558 && clips == 6554, "shared animations");
}

} // namespace

TEST_CASE("sdk_content_retail_packed_sprite") {
    CHECK_NOTHROW(synthetic());
}

TEST_CASE("sdk_content_disc_retail_packed_sprite" * doctest::skip(corpus::directory() == nullptr)) {
    CHECK_NOTHROW(retail(corpus::disc()));
}
