#pragma once

#include <content/retail/sprite.hpp>
#include <foundation/base/scalars.hpp>

namespace content::retail {

using namespace foundation::scalars;

struct SpriteRun {
    u8 control;
    u16 size;
    u16 distance; // zero denotes a literal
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
