#pragma once

#include <bof3/assets/formats/animation.hpp>
#include <engine/core/scalars.hpp>

#include "wire.hpp"

namespace bof3::assets::formats::wire {

enum class ClipSource : u8 { Sprite, Script };

SpriteAnimation ReadClip(Bytes bytes, ClipSource source);
Buffer WriteClip(const SpriteAnimation& clip, ClipSource source);

} // namespace bof3::assets::formats::wire
