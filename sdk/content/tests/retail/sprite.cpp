#include <content/retail/sprite.hpp>
#include <foundation/base/scalars.hpp>

#include "entries.hpp"
#include "sprite_fixture.hpp"

#include <doctest/doctest.h>

using namespace content::retail;
using namespace corpus;
using std::byte;

namespace {

void put16(std::vector<byte>& out, u16 value) {
    out.push_back(static_cast<byte>(value));
    out.push_back(static_cast<byte>(value >> 8));
}

void put32(std::vector<byte>& out, u32 value) {
    put16(out, static_cast<u16>(value));
    put16(out, static_cast<u16>(value >> 16));
}

std::vector<byte> sheet_body(u32 count, std::vector<byte> tokens) {
    std::vector<byte> body;
    put32(body, count);
    body.insert(body.end(), tokens.begin(), tokens.end());
    return body;
}

std::vector<u8> decode(const std::vector<byte>& body, u16 width_words, u16 height, u32 storage) {
    return decode_sprite_sheet(SpriteSheet{width_words, height, storage, body});
}

void decoded_sheets() {
    // Leading-history copies read the zero-filled window; overlapping copies reuse newly written bytes.
    require(decode(sheet_body(4, {byte{0x02}, byte{0xed}, byte{0x10}, byte{0xab}}), 2, 1, 2) ==
                std::vector<u8>{0, 0, 0, 0xab},
            "leading history");
    require(decode(sheet_body(4, {byte{0x01}, byte{0x41}, byte{0xee}, byte{0x10}}), 2, 1, 2) ==
                std::vector<u8>{0x41, 0x41, 0x41, 0x41},
            "overlap copy");

    // Longest copy token and a full literal flag byte followed by a reloaded flag.
    std::vector<u8> alternating;
    alternating.reserve(20);
    for (u32 i = 0; i < 20; ++i) alternating.push_back(static_cast<u8>(i % 2 ? 0x42 : 0x41));
    require(decode(sheet_body(20, {byte{0x03}, byte{0x41}, byte{0x42}, byte{0xee}, byte{0x1f}}), 10, 1, 2) ==
                alternating,
            "max copy length");
    std::vector<byte> literals{byte{0xff}};
    for (u32 i = 0; i < 8; ++i) literals.push_back(static_cast<byte>(i));
    literals.insert(literals.end(), {byte{0x03}, byte{8}, byte{9}});
    require(decode(sheet_body(10, literals), 5, 1, 2) == std::vector<u8>{0, 1, 2, 3, 4, 5, 6, 7, 8, 9}, "flag reload");

    // A full ring wrapped by literals, then a copy crossing index 511 back to zero.
    std::vector<byte> wrapped;
    for (u32 i = 0; i < 512; i += 8) {
        wrapped.push_back(byte{0xff});
        for (u32 j = 0; j < 8; ++j) wrapped.push_back(static_cast<byte>(i + j));
    }
    wrapped.insert(wrapped.end(), {byte{0x00}, byte{0xff}, byte{0x11}});
    auto wrapped_pixels = decode(sheet_body(516, wrapped), 258, 1, 2);
    require(wrapped_pixels.size() == 516 && wrapped_pixels[511] == 255 &&
                std::vector<u8>(wrapped_pixels.end() - 4, wrapped_pixels.end()) == std::vector<u8>{17, 18, 19, 20},
            "ring wrap");

    // Storage type 1 packs three 5-bit indices in each little-endian word.
    require(decode({byte{0xe1}, byte{0x03}, byte{0x11}, byte{0x00}}, 2, 1, 1) == std::vector<u8>{1, 31, 0, 17},
            "storage 1");
    reject([&] { (void)decode({byte{0xe1}, byte{0x03}, byte{0x11}}, 2, 1, 1); });

    // Truncated streams, declared-size mismatch, out-of-window and overrunning copies are rejected.
    reject([&] { (void)decode(sheet_body(4, {}), 2, 1, 2); });
    reject([&] { (void)decode(sheet_body(4, {byte{0x01}}), 2, 1, 2); });
    reject([&] { (void)decode(sheet_body(4, {byte{0x00}, byte{0xee}}), 2, 1, 2); });
    reject([&] { (void)decode(sheet_body(5, {byte{0x01}, byte{0x41}}), 2, 1, 2); });
    reject([&] { (void)decode(sheet_body(4, {byte{0x02}, byte{0xee}, byte{0x10}, byte{0xab}}), 2, 1, 2); });
    reject([&] { (void)decode(sheet_body(4, {byte{0x01}, byte{0x41}, byte{0xee}, byte{0x1f}}), 2, 1, 2); });
    reject([&] { (void)decode(sheet_body(4, {}), 2, 1, 0); });
    const auto overlap_body = sheet_body(4, {byte{0x01}, byte{0x41}, byte{0xee}, byte{0x10}});
    for (usize cut = 0; cut < overlap_body.size(); ++cut) {
        reject([&] {
            (void)decode(std::vector<byte>(overlap_body.begin(), overlap_body.begin() + static_cast<isize>(cut)), 2, 1,
                         2);
        });
    }
}

void synthetic() {
    decoded_sheets();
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
