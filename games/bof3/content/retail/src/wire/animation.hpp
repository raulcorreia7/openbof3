#pragma once

#include <bof3/content/retail/animation.hpp>
#include <engine/base/scalars.hpp>

#include "wire.hpp"

namespace bof3::retail::wire {

enum class ClipSource : u8 { sprite, script };

SpriteAnimation read_clip(Bytes bytes, ClipSource source);
Buffer write_clip(const SpriteAnimation& clip, ClipSource source);

} // namespace bof3::retail::wire
