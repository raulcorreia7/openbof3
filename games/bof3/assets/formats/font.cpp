#include <bof3/assets/formats/font.hpp>
#include <bof3/assets/formats/texture.hpp>
#include <engine/core/scalars.hpp>

#include <stdexcept>
#include <utility>

namespace bof3::assets::formats {

namespace {

constexpr u8 kAsciiPrintableStart = 0x20u;
constexpr u8 kGlyphIndexBase = 0x30u;
constexpr i32 kGlyphWidthPx = 8;
constexpr i32 kMessageGlyphHeightPx = 12;
constexpr i32 kSmallGlyphHeightPx = 8;
constexpr i32 kMessageGlyphTopPx = 72;
constexpr i32 kSmallGlyphTopPx = 120;
constexpr i32 kGlyphsPerRow = 31;
constexpr i32 kAsciiColumnsPerRow = 32;
constexpr i32 kMaxDigitIndex = 9;
constexpr i32 kDigitGlyphLeftPx = 176;
constexpr u8 kDigitGlyphTopPx = 208;
constexpr u32 kBitsPerPixel = 4;
constexpr u32 kBitsPerHalfword = 16;
constexpr u32 kPixelsPerHalfword = 4;
constexpr u16 kPixelIndexMask = 0x0Fu;
constexpr u16 kFontVramXWords = 960;
constexpr u16 kFontVramWidthWords = 64;
constexpr u16 kFontVramHeightPx = 256;

} // namespace

GlyphCell LookupGlyphCell(Face face, u8 code) {
    auto index = code - kGlyphIndexBase;
    switch (face) {
    case Face::Message:
    case Face::Small: {
        i32 height = face == Face::Message ? kMessageGlyphHeightPx : kSmallGlyphHeightPx;
        i32 top = face == Face::Message ? kMessageGlyphTopPx : kSmallGlyphTopPx;
        return {u8(index % kGlyphsPerRow * kGlyphWidthPx), u8(top + index / kGlyphsPerRow * height), u8(height)};
    }
    case Face::Ascii:
        if (code < kAsciiPrintableStart) break;
        return {u8(code % kAsciiColumnsPerRow * kGlyphWidthPx), u8((code / kAsciiColumnsPerRow - 1) * kGlyphWidthPx),
                static_cast<u8>(kGlyphWidthPx)};
    case Face::Digits:
        if (index < 0 || index > kMaxDigitIndex) break;
        return {u8(kDigitGlyphLeftPx + index * kGlyphWidthPx), kDigitGlyphTopPx, static_cast<u8>(kGlyphWidthPx)};
    }
    throw std::runtime_error("invalid font cell");
}

FontSheet ParseFont(std::span<const std::byte> bytes) {
    FontSheet::Page page;
    if (bytes.size() != page.size() / 2) throw std::runtime_error("invalid font page size");
    auto texture = ParseTexture(FontSheet::kUpload, bytes);
    usize i = 0;
    for (auto word : texture.image.words)
        for (u32 shift = 0; shift < kBitsPerHalfword; shift += kBitsPerPixel)
            page[i++] = (word >> shift) & kPixelIndexMask;
    return {page};
}

std::vector<std::byte> EncodeFont(const FontSheet& sheet) {
    WordGrid grid{kFontVramXWords, 0, kFontVramWidthWords, kFontVramHeightPx, {}};
    grid.words.reserve(sheet.indices.size() / kPixelsPerHalfword);
    for (usize i = 0; i < sheet.indices.size(); i += kPixelsPerHalfword) {
        u16 word = 0;
        for (u32 j = 0; j < kPixelsPerHalfword; ++j) {
            auto pixel = sheet.indices[i + j];
            if (pixel > kPixelIndexMask) throw std::runtime_error("font palette index exceeds four bits");
            word |= pixel << (kBitsPerPixel * j);
        }
        grid.words.push_back(word);
    }
    return EncodeTexture({FontSheet::kUpload, std::move(grid)});
}

} // namespace bof3::assets::formats
