#pragma once

#include <content/retail/addresses.hpp>
#include <foundation/base/scalars.hpp>

#include <cstddef>
#include <optional>
#include <span>
#include <vector>

namespace content::retail {

using namespace foundation::scalars;

// Coordinates and width are in VRAM words. Pixels retain their original bit packing.
struct WordGrid {
    u16 x, y, width, height;
    std::vector<u16> words;
};

enum class TimMode : u8 { indexed4, indexed8, direct15, direct24 };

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
    const PaletteArena arena = usa_addresses.palettes;
};

TimImage decode_tim(std::span<const std::byte> bytes);
std::vector<std::byte> encode_tim(const TimImage& tim);

TextureData parse_texture(u32 load_argument, std::span<const std::byte> payload);
std::vector<std::byte> encode_texture(const TextureData& texture);
PaletteData parse_palette(u32 address, std::span<const std::byte> payload, PaletteArena arena = usa_addresses.palettes);
std::vector<std::byte> encode_palette(const PaletteData& palette);

} // namespace content::retail
