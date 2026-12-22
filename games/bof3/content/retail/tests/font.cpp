#include <bof3/content/retail/font.hpp>
#include <bof3/content/retail/localization_registry.hpp>

#include "entries.hpp"

#include <doctest/doctest.h>

using namespace bof3::retail;
using namespace corpus;

namespace {

void synthetic() {
    std::vector<std::byte> bytes(32768);
    bytes[2048] = std::byte{0xd3};
    auto sheet = parse_font(bytes);
    require(sheet.indices[128] == 3 && sheet.indices[129] == 13 && encode_font(sheet) == bytes, "font tile order");
    auto indices = sheet.indices;
    indices[0] = 16;
    reject([&] { encode_font({indices}); });
    reject([&] { parse_font(std::span(bytes).first(32767)); });
    require(glyph_cell(Face::message, 0x12).x == 16 && glyph_cell(Face::message, 0x4f).y == 84 &&
                glyph_cell(Face::small, 0x4f).y == 128 && glyph_cell(Face::ascii, 0x41).y == 8 &&
                glyph_cell(Face::digits, 0x39).x == 248,
            "glyph coordinates");
    reject([] { glyph_cell(Face::digits, 0x3a); });
}

void retail(const Disc& bin) {
    entries<FontSheet>(bin, "font", 2, [](const FontSheet&) {}, localization_formats());
}

} // namespace

TEST_CASE("bof3_retail_font") {
    CHECK_NOTHROW(synthetic());
}

TEST_CASE("bof3_retail_disc_font" * doctest::skip(corpus::directory() == nullptr)) {
    CHECK_NOTHROW(retail(corpus::disc()));
}
