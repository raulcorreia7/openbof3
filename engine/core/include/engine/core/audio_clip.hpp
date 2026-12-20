#pragma once

#include <foundation/base/types.hpp>

#include <vector>

namespace engine::audio {

struct AudioClip {
    foundation::types::u32 sample_rate = 48000;
    foundation::types::u32 channels = 2;
    std::vector<foundation::types::f32> pcm_interleaved;
};

} // namespace engine::audio
