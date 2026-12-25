#pragma once

#include <bof3/assets/formats/sprite.hpp>
#include <engine/core/scalars.hpp>

namespace bof3::assets::formats {

using ::core::u16;
using ::core::u8;
struct SpriteRun {
    u8 control;
    u16 size;
    u16 distance; // zero denotes a literal
};

class PackedSprite {
public:
    const SpriteData& Sprite() const& { return m_sprite; }
    std::span<const SpriteRun> Runs() const { return m_runs; }

private:
    explicit PackedSprite(SpriteData sprite);
    SpriteData m_sprite;
    std::vector<SpriteRun> m_runs;
    std::vector<std::byte> m_tail;
    friend PackedSprite ParsePackedSprite(std::span<const std::byte>);
    friend std::vector<std::byte> EncodePackedSprite(const PackedSprite&);
};

PackedSprite ParsePackedSprite(std::span<const std::byte> input);
std::vector<std::byte> EncodePackedSprite(const PackedSprite& sprite);

} // namespace bof3::assets::formats
