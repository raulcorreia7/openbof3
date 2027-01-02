#pragma once

#include <bof3/assets/formats/addresses.hpp>
#include <engine/core/scalars.hpp>

#include <cstddef>
#include <optional>
#include <span>
#include <vector>

namespace bof3::assets::formats {

using ::core::u16;
using ::core::u32;
using ::core::u8;
// Coordinates and width are in VRAM words. Pixels retain their original bit packing.
struct WordGrid {
    u16 x, y, width, height;
    std::vector<u16> words;
};

enum class TimMode : u8 { Indexed4, Indexed8, Direct15, Direct24 };

struct TimImage {
    const TimMode mode;
    const std::optional<WordGrid> clut;
    const WordGrid image;
    const std::vector<std::byte> trailing{};
    const u32 reserved_flags = 0;
};

struct TextureData {
    const u32 load_argument;
    const WordGrid image;
};

struct PaletteData {
    const u32 address;
    const std::vector<u16> colors;
    const PaletteArena arena = kUsaAddresses.palettes;
};

// Direct24 stores RGB triplets in little-endian VRAM words. Each row starts on a word boundary.
[[nodiscard]] constexpr u32 Direct24Width(const WordGrid& image) noexcept {
    return static_cast<u32>(image.width) * 2u / 3u;
}
[[nodiscard]] bool DecodeDirect24Rgba(const WordGrid& image, std::span<std::byte> rgba) noexcept;

TimImage DecodeTim(std::span<const std::byte> bytes);
std::vector<std::byte> EncodeTim(const TimImage& tim);

TextureData ParseTexture(u32 load_argument, std::span<const std::byte> payload);
std::vector<std::byte> EncodeTexture(const TextureData& texture);
PaletteData ParsePalette(u32 address, std::span<const std::byte> payload, PaletteArena arena = kUsaAddresses.palettes);
std::vector<std::byte> EncodePalette(const PaletteData& palette);

} // namespace bof3::assets::formats
