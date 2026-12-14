#pragma once

#include <content/retail/animation.hpp>

#include "wire.hpp"

namespace content::retail::wire {

enum class ClipSource { sprite, script };

SpriteAnimation read_clip(Bytes bytes, ClipSource source);
Buffer write_clip(const SpriteAnimation& clip, ClipSource source);

} // namespace content::retail::wire
