#pragma once

#include <engine/base/types.hpp>

#include <vector>

namespace core {

struct AudioClip {
    static constexpr core::u32 kDefaultSampleRateHz = 48000u;

    core::u32 sample_rate = kDefaultSampleRateHz;
    core::u32 channels = 2;
    std::vector<core::f32> pcm_interleaved;
};

} // namespace core
