#include <bof3/assets/formats/encounters.hpp>
#include <engine/core/scalars.hpp>

#include "entries.hpp"

#include <doctest/doctest.h>

using namespace corpus;
using namespace bof3::assets::formats;
using std::byte;

namespace {

void Synthetic() {
    std::vector<byte> bytes(0x489);
    bytes[0] = byte{7};
    bytes[1] = byte{255};
    constexpr core::u32 kLast = 72 + 7 * 136;
    bytes[kLast + 33] = byte{1};
    bytes[kLast + 47] = byte{0xca};
    bytes[kLast + 115] = byte{0xab};
    bytes[kLast + 128] = byte{7};
    bytes[kLast + 135] = byte{0xcd};
    bytes.back() = byte{0xab};
    auto block = ParseEncounters(bytes);
    const auto& enemy = block.enemies.back();
    Require(enemy.hp == 256 && enemy.actions[3].skills[7] == 0xab && enemy.steal.flags == 0xca, "enemy fields");
    Require(EncodeEncounters(block) == bytes, "opaque enemy bytes");
    auto rows = block.encounters;
    rows[0].enemies[1] = 8;
    Reject([&] { EncodeEncounters({rows, block.enemies, {}}); });
    Reject([&] { ParseEncounters(std::span(bytes).first(0x487)); });
    bytes[kLast + 128] = byte{8};
    Reject([&] { ParseEncounters(bytes); });
    bytes[kLast + 128] = byte{7};
    bytes[0] = byte{8};
    Reject([&] { ParseEncounters(bytes); });
}

void Retail(const Disc& bin) {
    Entries<EncounterBlock>(bin, "area-encounters", 200, [](const EncounterBlock& block) {
        Require(block.tail.empty(), "unexpected encounter suffix");
    });
}

} // namespace

TEST_CASE("bof3_retail_encounters") {
    CHECK_NOTHROW(Synthetic());
}

TEST_CASE("bof3_retail_disc_encounters" * doctest::skip(corpus::Directory() == nullptr)) {
    CHECK_NOTHROW(Retail(corpus::OpenDisc()));
}
