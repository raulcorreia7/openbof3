#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace content::retail {

struct SpriteStep {
    std::uint8_t delay, target; // delay >= 128 selects a step instead of a frame
};

struct SpriteCell {
    std::uint8_t size_flags;
    std::int8_t x, y;
    std::uint8_t u, v;
};

struct SpriteAnimation {
    std::vector<SpriteStep> steps;
    std::vector<std::vector<SpriteCell>> frames;
    std::vector<std::byte> padding;
};

struct AnimationStream {
    const SpriteAnimation clip;
};

AnimationStream parse_animation(std::span<const std::byte> bytes);
std::vector<std::byte> encode_animation(const AnimationStream& stream);

} // namespace content::retail
