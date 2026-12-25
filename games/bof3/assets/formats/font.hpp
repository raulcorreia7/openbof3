#pragma once

#include <engine/core/scalars.hpp>

#include <array>
#include <cstddef>
#include <span>
#include <vector>

namespace bof3::assets::formats {

using ::core::u32;
using ::core::u8;
using ::core::usize;
struct FontSheet {
    static constexpr u32 kUpload = 0x1e000200;
    static constexpr usize kPageDimensionPx = 256;
    using Page = std::array<u8, kPageDimensionPx * kPageDimensionPx>;
    const Page indices;
};

enum class Face : u8 { Message, Small, Ascii, Digits };

struct GlyphCell {
    u8 x, y, height;
};

GlyphCell LookupGlyphCell(Face face, u8 code);
FontSheet ParseFont(std::span<const std::byte> bytes);
std::vector<std::byte> EncodeFont(const FontSheet& sheet);

} // namespace bof3::assets::formats
