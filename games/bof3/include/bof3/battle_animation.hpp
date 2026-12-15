#pragma once

#include <openbof3/sdk/host_bridge.hpp>

#include <algorithm>
#include <cmath>
#include <vector>

namespace bof3 {

using namespace engine::types;

struct BattleStep {
    u32 end_tick;
    u32 frame;
};

struct BattleClip {
    std::vector<engine::sim::RenderImage> frames;
    std::vector<BattleStep> steps;
    u32 loop_start = 0;

    [[nodiscard]] u32 duration() const { return steps.empty() ? 0u : steps.back().end_tick; }

    [[nodiscard]] const engine::sim::RenderImage* sample(u32 tick) const {
        const auto period = duration();
        if (!period || loop_start >= period) return nullptr;
        if (tick >= period) tick = loop_start + (tick - loop_start) % (period - loop_start);
        const auto step = std::ranges::upper_bound(steps, tick, {}, &BattleStep::end_tick);
        return step != steps.end() && step->frame < frames.size() ? &frames[step->frame] : nullptr;
    }

    [[nodiscard]] const engine::sim::RenderImage* sample_at(f32 seconds, f32 frame_rate_hz = 30.0f) const {
        if (!std::isfinite(seconds) || seconds < 0.0f) return sample(0u);
        return sample(static_cast<u32>(seconds * frame_rate_hz));
    }
};

struct BattleAnimation {
    BattleClip idle;
    BattleClip attack;
};

} // namespace bof3
