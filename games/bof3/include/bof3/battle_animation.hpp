#pragma once

#include <openbof3/sdk/host_bridge.hpp>

#include <algorithm>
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
};

struct BattleAnimation {
    BattleClip idle;
    BattleClip attack;
};

} // namespace bof3
