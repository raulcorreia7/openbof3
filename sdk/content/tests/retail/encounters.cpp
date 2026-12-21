#include <content/retail/encounters.hpp>
#include <foundation/base/scalars.hpp>

#include "entries.hpp"

#include <doctest/doctest.h>

using namespace corpus;
using namespace content::retail;
using std::byte;

namespace {

void synthetic() {
    std::vector<byte> bytes(0x489);
    bytes[0] = byte{7};
    bytes[1] = byte{255};
    constexpr foundation::scalars::u32 last = 72 + 7 * 136;
    bytes[last + 33] = byte{1};
    bytes[last + 47] = byte{0xca};
    bytes[last + 115] = byte{0xab};
    bytes[last + 128] = byte{7};
    bytes[last + 135] = byte{0xcd};
    bytes.back() = byte{0xab};
    auto block = parse_encounters(bytes);
    const auto& enemy = block.enemies.back();
    require(enemy.hp == 256 && enemy.actions[3].skills[7] == 0xab && enemy.steal.flags == 0xca, "enemy fields");
    require(encode_encounters(block) == bytes, "opaque enemy bytes");
    auto rows = block.encounters;
    rows[0].enemies[1] = 8;
    reject([&] { encode_encounters({rows, block.enemies, {}}); });
    reject([&] { parse_encounters(std::span(bytes).first(0x487)); });
    bytes[last + 128] = byte{8};
    reject([&] { parse_encounters(bytes); });
    bytes[last + 128] = byte{7};
    bytes[0] = byte{8};
    reject([&] { parse_encounters(bytes); });
}

void retail(const Disc& bin) {
    entries<EncounterBlock>(bin, "area-encounters", 200, [](const EncounterBlock& block) {
        require(block.tail.empty(), "unexpected encounter suffix");
    });
}

} // namespace

TEST_CASE("sdk_content_retail_encounters") {
    CHECK_NOTHROW(synthetic());
}

TEST_CASE("sdk_content_disc_retail_encounters" * doctest::skip(corpus::directory() == nullptr)) {
    CHECK_NOTHROW(retail(corpus::disc()));
}
