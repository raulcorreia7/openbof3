#pragma once

#include <bof3/assets/formats/animation.hpp>
#include <engine/core/scalars.hpp>

#include <array>
#include <cstddef>
#include <span>
#include <vector>

namespace bof3::assets::formats {

using ::core::u16;
using ::core::u32;
using ::core::u8;
using ::core::usize;
struct SpriteSheet {
    u16 width_words, height;
    u32 storage;
    std::vector<std::byte> body;
};

struct SpriteRecord {
    u8 sheet, animation, mirror;
};

inline constexpr usize kSpritePaletteColorCount = 32;

struct SpriteSection {
    std::vector<SpriteSheet> sheets;
    std::vector<std::array<u16, kSpritePaletteColorCount>> palettes;
    // Multiple actor animation slots can address the same stored clip.
    std::vector<u16> animation_slots;
    std::vector<SpriteAnimation> animations;
    std::vector<SpriteRecord> records;
    std::vector<std::byte> tail;
};

class SpriteData {
public:
    std::span<const SpriteSection> Sections() const { return m_sections; }

private:
    SpriteData() = default;
    std::vector<SpriteSection> m_sections;
    friend SpriteData ParseSprite(std::span<const std::byte>);
};

SpriteData ParseSprite(std::span<const std::byte> payload);
std::vector<std::byte> EncodeSprite(const SpriteData& sprite);

// Palette-index pixels in scanline order for storage variants 1 and 2.
std::vector<u8> DecodeSpriteSheet(const SpriteSheet& sheet);

} // namespace bof3::assets::formats
