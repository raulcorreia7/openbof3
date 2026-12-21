#pragma once

#include <content/retail/animation.hpp>
#include <foundation/base/scalars.hpp>

#include <array>
#include <cstddef>
#include <span>
#include <vector>

namespace content::retail {

using namespace foundation::scalars;

struct SpriteSheet {
    u16 width_words, height;
    u32 storage;
    std::vector<std::byte> body;
};

struct SpriteRecord {
    u8 sheet, animation, mirror;
};

struct SpriteSection {
    std::vector<SpriteSheet> sheets;
    std::vector<std::array<u16, 32>> palettes;
    // Multiple actor animation slots can address the same stored clip.
    std::vector<u16> animation_slots;
    std::vector<SpriteAnimation> animations;
    std::vector<SpriteRecord> records;
    std::vector<std::byte> tail;
};

class SpriteData {
public:
    std::span<const SpriteSection> sections() const { return sections_; }

private:
    SpriteData() = default;
    std::vector<SpriteSection> sections_;
    friend SpriteData parse_sprite(std::span<const std::byte>);
};

SpriteData parse_sprite(std::span<const std::byte> payload);
std::vector<std::byte> encode_sprite(const SpriteData& sprite);

// Palette-index pixels in scanline order for storage variants 1 and 2.
std::vector<u8> decode_sprite_sheet(const SpriteSheet& sheet);

} // namespace content::retail
