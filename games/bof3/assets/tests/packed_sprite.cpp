#include <bof3/assets/formats/packed_sprite.hpp>
#include <engine/core/scalars.hpp>

#include "entries.hpp"
#include "sprite_fixture.hpp"

#include <doctest/doctest.h>

using namespace bof3::assets::formats;
using namespace corpus;
using std::byte;

namespace {

void Synthetic() {
    auto raw = SpriteFixture();
    std::vector packed{byte{125}, byte{0}, byte{0}, byte{0}, byte{255}, byte{255}, byte{16}, byte{21}};
    packed.insert(packed.end(), raw.begin(), raw.begin() + 37);
    // Copy 62 zeros from distance one, then the remaining 26 literals.
    packed.insert(packed.end(), {byte{0xef}, byte{255}, byte{44}, byte{16}, byte{10}});
    packed.insert(packed.end(), raw.begin() + 99, raw.end());
    packed.insert(packed.end(), {byte{255}, byte{0xad}});
    auto sprite = ParsePackedSprite(packed);
    Require(sprite.Runs().size() == 3 && sprite.Runs()[1].distance == 1, "overlap");
    Require(EncodeSprite(sprite.Sprite()) == raw, "expanded sprite");
    Require(EncodePackedSprite(sprite) == packed, "original run controls or tail changed");
    for (core::i32 pos : {0, 4, 6, 7, 45, 46, 47, 49}) {
        auto bad = packed;
        bad[pos] = byte{};
        Reject([&] { ParsePackedSprite(bad); });
    }
    for (usize i = 0; i + 1 < packed.size(); ++i) Reject([&] { ParsePackedSprite(std::span(packed).first(i)); });
}

void Retail(const Disc& bin) {
    usize slots = 0;
    usize clips = 0;
    Entries<PackedSprite>(bin, "packed-sprite", 65, [&](const PackedSprite& packed) {
        Require(packed.Sprite().Sections().size() == 3, "missing sprite sections");
        for (const auto& section : packed.Sprite().Sections()) {
            slots += section.animation_slots.size();
            clips += section.animations.size();
        }
    });
    Require(slots == 6558 && clips == 6554, "shared animations");
}

} // namespace

TEST_CASE("bof3_retail_packed_sprite") {
    CHECK_NOTHROW(Synthetic());
}

TEST_CASE("bof3_retail_disc_packed_sprite" * doctest::skip(corpus::Directory() == nullptr)) {
    CHECK_NOTHROW(Retail(corpus::OpenDisc()));
}
