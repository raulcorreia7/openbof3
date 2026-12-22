#pragma once

#include <engine/base/types.hpp>

#include <vector>

namespace audio {

struct AudioClip {
    core::u32 sample_rate = 48000;
    core::u32 channels = 2;
    std::vector<core::f32> pcm_interleaved;
};

} // namespace audio
