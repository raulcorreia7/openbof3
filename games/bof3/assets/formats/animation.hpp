#pragma once

#include <engine/core/scalars.hpp>

#include <cstddef>
#include <span>
#include <vector>

namespace bof3::assets::formats {

using ::core::i8;
using ::core::u8;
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

AnimationStream ParseAnimation(std::span<const std::byte> bytes);
std::vector<std::byte> EncodeAnimation(const AnimationStream& stream);

} // namespace bof3::assets::formats
