#pragma once

#include <content/retail/addresses.hpp>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

namespace content::retail {

// Coordinates and width are in VRAM words. Pixels retain their original bit packing.
struct WordGrid {
    std::uint16_t x, y, width, height;
    std::vector<std::uint16_t> words;
};

enum class TimMode : std::uint8_t { indexed4, indexed8, direct15, direct24 };

struct TimImage {
    const TimMode mode;
    const std::optional<WordGrid> clut;
    const WordGrid image;
    const std::vector<std::byte> trailing{};
    const std::uint32_t reserved_flags = 0;
};

struct TextureData {
    const std::uint32_t load_argument;
    const WordGrid image;
};

struct PaletteData {
    const std::uint32_t address;
    const std::vector<std::uint16_t> colors;
    const PaletteArena arena = usa_addresses.palettes;
};

TimImage decode_tim(std::span<const std::byte> bytes);
std::vector<std::byte> encode_tim(const TimImage& tim);

TextureData parse_texture(std::uint32_t load_argument, std::span<const std::byte> payload);
std::vector<std::byte> encode_texture(const TextureData& texture);
PaletteData parse_palette(std::uint32_t address, std::span<const std::byte> payload,
                          PaletteArena arena = usa_addresses.palettes);
std::vector<std::byte> encode_palette(const PaletteData& palette);

} // namespace content::retail
