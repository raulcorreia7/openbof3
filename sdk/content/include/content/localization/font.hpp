#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace content::localization {

struct FontSheet {
    static constexpr std::uint32_t upload = 0x1e000200;
    using Page = std::array<std::uint8_t, 256 * 256>;
    const Page indices;
};

enum class Face : std::uint8_t { message, small, ascii, digits };

struct GlyphCell {
    std::uint8_t x, y, height;
};

GlyphCell glyph_cell(Face face, std::uint8_t code);
FontSheet parse_font(std::span<const std::byte> bytes);
std::vector<std::byte> encode_font(const FontSheet& sheet);

} // namespace content::localization
