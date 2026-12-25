#pragma once

#include <engine/client/audio.hpp>

#include <algorithm>
#include <cmath>

namespace client {

struct SoundWorld::FdnReverbState {
    static constexpr usize kLines = 8u;
    static constexpr usize kDelayFrames = 2048u;
    std::array<std::array<f32, kDelayFrames>, kLines> lines{};
    std::array<f32, kLines> lp{};
    usize cursor = 0u;
    f32 wet = 0.0f;
    bool active = false;
};

} // namespace client

namespace client::detail {

inline constexpr f32 kMinPanDistance = 1e-4f;

// Projects a world-space offset onto the listener's stereo right axis in [-1, 1].
[[nodiscard]] inline f32 ComputeSpatialPan(Vec3 pos, Vec3 listener_pos, Vec3 listener_right) noexcept {
    const Vec3 rel = pos - listener_pos;
    const f32 dist = std::sqrt(rel.x * rel.x + rel.y * rel.y + rel.z * rel.z);
    return dist > kMinPanDistance
               ? std::clamp((rel.x * listener_right.x + rel.y * listener_right.y + rel.z * listener_right.z) / dist,
                            -1.0f, 1.0f)
               : 0.0f;
}

inline void AdvanceRampRt(f32& value, f32 target, f32 step, u32& ramp_frames) noexcept {
    if (ramp_frames == 0u) return;
    --ramp_frames;
    value = (ramp_frames == 0u) ? target : (value + step);
}

} // namespace client::detail
