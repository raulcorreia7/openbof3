#include <content/localization/font.hpp>
#include <content/retail/texture.hpp>

#include <stdexcept>
#include <utility>

namespace content::localization {

GlyphCell glyph_cell(Face face, std::uint8_t code) {
    auto index = code - 0x30;
    switch (face) {
    case Face::message:
    case Face::small: {
        int height = face == Face::message ? 12 : 8;
        int top = face == Face::message ? 72 : 120;
        return {std::uint8_t(index % 31 * 8), std::uint8_t(top + index / 31 * height), std::uint8_t(height)};
    }
    case Face::ascii:
        if (code < 0x20) break;
        return {std::uint8_t(code % 32 * 8), std::uint8_t((code / 32 - 1) * 8), 8};
    case Face::digits:
        if (index < 0 || index > 9) break;
        return {std::uint8_t(176 + index * 8), 208, 8};
    }
    throw std::runtime_error("invalid font cell");
}

FontSheet parse_font(std::span<const std::byte> bytes) {
    FontSheet::Page page;
    if (bytes.size() != page.size() / 2) throw std::runtime_error("invalid font page size");
    auto texture = retail::parse_texture(FontSheet::upload, bytes);
    std::size_t i = 0;
    for (auto word : texture.image.words)
        for (unsigned shift = 0; shift < 16; shift += 4) page[i++] = (word >> shift) & 15;
    return {page};
}

std::vector<std::byte> encode_font(const FontSheet& sheet) {
    retail::WordGrid grid{960, 0, 64, 256, {}};
    grid.words.reserve(sheet.indices.size() / 4);
    for (std::size_t i = 0; i < sheet.indices.size(); i += 4) {
        std::uint16_t word = 0;
        for (unsigned j = 0; j < 4; ++j) {
            auto pixel = sheet.indices[i + j];
            if (pixel > 15) throw std::runtime_error("font palette index exceeds four bits");
            word |= pixel << (4 * j);
        }
        grid.words.push_back(word);
    }
    return retail::encode_texture({FontSheet::upload, std::move(grid)});
}

} // namespace content::localization
