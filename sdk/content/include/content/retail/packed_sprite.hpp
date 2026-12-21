#pragma once

#include <content/retail/sprite.hpp>

namespace content::retail {

struct SpriteRun {
    std::uint8_t control;
    std::uint16_t size;
    std::uint16_t distance; // zero denotes a literal
};

class PackedSprite {
public:
    const SpriteData& sprite() const& { return sprite_; }
    std::span<const SpriteRun> runs() const { return runs_; }

private:
    explicit PackedSprite(SpriteData sprite);
    SpriteData sprite_;
    std::vector<SpriteRun> runs_;
    std::vector<std::byte> tail_;
    friend PackedSprite parse_packed_sprite(std::span<const std::byte>);
    friend std::vector<std::byte> encode_packed_sprite(const PackedSprite&);
};

PackedSprite parse_packed_sprite(std::span<const std::byte> input);
std::vector<std::byte> encode_packed_sprite(const PackedSprite& sprite);

} // namespace content::retail
