#pragma once

#include <content/retail/animation.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace content::retail {

struct SpriteSheet {
    std::uint16_t width_words, height;
    std::uint32_t storage;
    std::vector<std::byte> body;
};

struct SpriteRecord {
    std::uint8_t sheet, animation, mirror;
};

struct SpriteSection {
    std::vector<SpriteSheet> sheets;
    std::vector<std::array<std::uint16_t, 32>> palettes;
    // Multiple actor animation slots can address the same stored clip.
    std::vector<std::uint16_t> animation_slots;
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

} // namespace content::retail
