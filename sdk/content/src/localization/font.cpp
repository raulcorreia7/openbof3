#include <content/localization/font.hpp>
#include <content/retail/texture.hpp>
#include <foundation/base/scalars.hpp>

#include <stdexcept>
#include <utility>

namespace content::localization {

namespace {

constexpr u8 kAsciiPrintableStart = 0x20u;
constexpr u8 kGlyphIndexBase = 0x30u;

} // namespace

GlyphCell glyph_cell(Face face, u8 code) {
    auto index = code - kGlyphIndexBase;
    switch (face) {
    case Face::message:
    case Face::small: {
        i32 height = face == Face::message ? 12 : 8;
        i32 top = face == Face::message ? 72 : 120;
        return {u8(index % 31 * 8), u8(top + index / 31 * height), u8(height)};
    }
    case Face::ascii:
        if (code < kAsciiPrintableStart) break;
        return {u8(code % 32 * 8), u8((code / 32 - 1) * 8), 8};
    case Face::digits:
        if (index < 0 || index > 9) break;
        return {u8(176 + index * 8), 208, 8};
    }
    throw std::runtime_error("invalid font cell");
}

FontSheet parse_font(std::span<const std::byte> bytes) {
    FontSheet::Page page;
    if (bytes.size() != page.size() / 2) throw std::runtime_error("invalid font page size");
    auto texture = retail::parse_texture(FontSheet::upload, bytes);
    usize i = 0;
    for (auto word : texture.image.words)
        for (u32 shift = 0; shift < 16; shift += 4) page[i++] = (word >> shift) & 15;
    return {page};
}

std::vector<std::byte> encode_font(const FontSheet& sheet) {
    retail::WordGrid grid{960, 0, 64, 256, {}};
    grid.words.reserve(sheet.indices.size() / 4);
    for (usize i = 0; i < sheet.indices.size(); i += 4) {
        u16 word = 0;
        for (u32 j = 0; j < 4; ++j) {
            auto pixel = sheet.indices[i + j];
            if (pixel > 15) throw std::runtime_error("font palette index exceeds four bits");
            word |= pixel << (4 * j);
        }
        grid.words.push_back(word);
    }
    return retail::encode_texture({FontSheet::upload, std::move(grid)});
}

} // namespace content::localization
