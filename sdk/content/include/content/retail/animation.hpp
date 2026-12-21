#pragma once

#include <foundation/base/scalars.hpp>

#include <cstddef>
#include <span>
#include <vector>

namespace content::retail {

using namespace foundation::scalars;

struct SpriteStep {
    u8 delay, target; // delay >= 128 selects a step instead of a frame
};

struct SpriteCell {
    u8 size_flags;
    i8 x, y;
    u8 u, v;

    bool operator==(const SpriteCell&) const = default;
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
