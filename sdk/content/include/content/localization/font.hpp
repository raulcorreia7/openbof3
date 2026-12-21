#pragma once

#include <foundation/base/scalars.hpp>

#include <array>
#include <cstddef>
#include <span>
#include <vector>

namespace content::localization {

using namespace foundation::scalars;

struct FontSheet {
    static constexpr u32 upload = 0x1e000200;
    using Page = std::array<u8, 256 * 256>;
    const Page indices;
};

enum class Face : u8 { message, small, ascii, digits };

struct GlyphCell {
    u8 x, y, height;
};

GlyphCell glyph_cell(Face face, u8 code);
FontSheet parse_font(std::span<const std::byte> bytes);
std::vector<std::byte> encode_font(const FontSheet& sheet);

} // namespace content::localization
