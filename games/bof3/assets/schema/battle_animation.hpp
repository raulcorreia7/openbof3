#pragma once

#include <openbof/sdk/host_bridge.hpp>

#include <algorithm>
#include <cmath>
#include <vector>

namespace bof3 {

using ::core::f32;
using ::core::u32;
struct BattleStep {
    u32 end_tick;
    u32 frame;
};

struct BattleClip {
    std::vector<sim::RenderImage> frames;
    std::vector<BattleStep> steps;
    u32 loop_start = 0;

    [[nodiscard]] u32 Duration() const { return steps.empty() ? 0u : steps.back().end_tick; }

    [[nodiscard]] const sim::RenderImage* Sample(u32 tick) const {
        const auto period = Duration();
        if (!period || loop_start >= period) return nullptr;
        if (tick >= period) tick = loop_start + (tick - loop_start) % (period - loop_start);
        const auto step = std::ranges::upper_bound(steps, tick, {}, &BattleStep::end_tick);
        return step != steps.end() && step->frame < frames.size() ? &frames[step->frame] : nullptr;
    }

    static constexpr f32 kDefaultFrameRateHz = 30.0f;

    [[nodiscard]] const sim::RenderImage* SampleAt(f32 seconds, f32 frame_rate_hz = kDefaultFrameRateHz) const {
        if (!std::isfinite(seconds) || seconds < 0.0f) return Sample(0u);
        return Sample(static_cast<u32>(seconds * frame_rate_hz));
    }
};

struct BattleAnimation {
    BattleClip idle;
    BattleClip attack;
};

} // namespace bof3
