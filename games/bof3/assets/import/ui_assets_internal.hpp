#pragma once

#include <bof3/assets/formats/texture.hpp>
#include <bof3/assets/schema/ui_art.hpp>

#include "area_sprites.hpp"

#include <stdexcept>
#include <vector>

namespace bof3::assets::import::ui_assets {

using bof3::assets::formats::EmiArchive;
using bof3::assets::formats::WordGrid;
using sim::RenderImage;

inline constexpr u32 kUiTextureFileType = 3u;
inline constexpr u32 kWordBits = 16u;
inline constexpr usize kRgbaBytesPerPixel = 4u;
inline constexpr u32 kBpp4 = 4u;
inline constexpr u32 kBpp8 = 8u;

inline WordGrid Texture(const EmiArchive& archive, u32 upload) {
    return bof3::assets::formats::ParseTexture(upload, Entry(archive, upload, kUiTextureFileType)).image;
}

inline std::vector<u16> Palette(const EmiArchive& archive, u32 address) {
    return bof3::assets::formats::ParsePalette(address, Entry(archive, address)).colors;
}

struct Sheet {
    const WordGrid& grid;
    Span<u16> colors;
    u32 bits;

    u16 Sample(u32 x, u32 y, u32 clut) const {
        const u32 pixels = kWordBits / bits;
        if (x / pixels >= grid.width || y >= grid.height) throw std::runtime_error("invalid UI texture coordinates");
        const auto word = u32{grid.words[usize{y} * grid.width + x / pixels]};
        const auto count = 1u << bits;
        const auto index = clut * count + ((word >> (x % pixels * bits)) & (count - 1u));
        if (index >= colors.size()) throw std::runtime_error("missing UI palette");
        return colors[index];
    }
};

inline RenderImage Decode(u32 width, u32 height, const auto& sample) {
    RenderImage image{};
    image.width = width;
    image.height = height;
    image.rgba.resize(usize{width} * height * kRgbaBytesPerPixel);
    for (u32 y = 0; y < height; ++y) {
        for (u32 x = 0; x < width; ++x) {
            const u32 color = sample(x, y);
            if (color == 0u) continue;
            WriteRgb555Rgba(image.rgba, (usize{y} * width + x) * kRgbaBytesPerPixel, color);
        }
    }
    return image;
}

inline RenderImage Region(Sheet sheet, u32 clut, u32 left, u32 top, u32 width, u32 height) {
    return Decode(width, height, [&](u32 x, u32 y) { return sheet.Sample(left + x, top + y, clut); });
}

void DecodeMenuChrome(std::vector<RenderImage>& art, const EmiArchive& start, const WordGrid& font,
                      Span<u16> text_colors, Span<u16> frame_colors, Span<u16> face_colors);

} // namespace bof3::assets::import::ui_assets
