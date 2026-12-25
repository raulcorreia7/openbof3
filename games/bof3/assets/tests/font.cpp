#include <bof3/assets/formats/font.hpp>
#include <bof3/assets/formats/localization_registry.hpp>

#include "entries.hpp"

#include <doctest/doctest.h>

using namespace bof3::assets::formats;
using namespace corpus;

namespace {

void Synthetic() {
    std::vector<std::byte> bytes(32768);
    bytes[2048] = std::byte{0xd3};
    auto sheet = ParseFont(bytes);
    Require(sheet.indices[128] == 3 && sheet.indices[129] == 13 && EncodeFont(sheet) == bytes, "font tile order");
    auto indices = sheet.indices;
    indices[0] = 16;
    Reject([&] { EncodeFont({indices}); });
    Reject([&] { ParseFont(std::span(bytes).first(32767)); });
    Require(LookupGlyphCell(Face::Message, 0x12).x == 16 && LookupGlyphCell(Face::Message, 0x4f).y == 84 &&
                LookupGlyphCell(Face::Small, 0x4f).y == 128 && LookupGlyphCell(Face::Ascii, 0x41).y == 8 &&
                LookupGlyphCell(Face::Digits, 0x39).x == 248,
            "glyph coordinates");
    Reject([] { LookupGlyphCell(Face::Digits, 0x3a); });
}

void Retail(const Disc& bin) {
    Entries<FontSheet>(bin, "font", 2, [](const FontSheet&) {}, LocalizationFormats());
}

} // namespace

TEST_CASE("bof3_retail_font") {
    CHECK_NOTHROW(Synthetic());
}

TEST_CASE("bof3_retail_disc_font" * doctest::skip(corpus::Directory() == nullptr)) {
    CHECK_NOTHROW(Retail(corpus::OpenDisc()));
}
