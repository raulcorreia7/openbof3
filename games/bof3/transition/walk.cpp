#include <bof3/field_controls.hpp>

#include "session_field.h"
#include "session_walk.h"

using Step = bof3::WalkStep;

int session_walk_hook(int x, int y, WalkHook scenario, WalkHook fallback) {
    return session_field_controls().walk.test(x, y, scenario, fallback);
}

WalkDecision session_walk(unsigned terrain, unsigned facing, unsigned rate, int wide, int camera) {
    // The original hooks may suspend. Never borrow the world's controls across a dispatch.
    const auto walk = session_field_controls().walk;
    const Step::Attempt attempt{static_cast<Step::Terrain>(terrain), static_cast<Step::Facing>(facing), rate, wide != 0,
                                camera != 0};
    constexpr Step::Effects effects{[](unsigned ticks, unsigned distance, bool skip) {
                                        return static_cast<Step::Hit>(walk_project(ticks, distance, skip));
                                    },
                                    [](bool stage) {
                                        const auto h = walk_height(stage);
                                        return Step::Height{h.floor, h.actor, h.step != 0};
                                    },
                                    [](bool stage) {
                                        const auto link = walk_link(stage);
                                        return Step::Link{link.found != 0, link.leader != 0};
                                    },
                                    walk_read_floor,
                                    [] { return walk_set_palette() != 0; },
                                    [](bool sound) { walk_play_exit(sound); }};
    const auto result = walk.advance(walk.rules, attempt, effects);
    const auto action = result.action == Step::Action::Interrupted ? 255u : static_cast<unsigned>(result.action);
    using enum Step::Entry;
    return {action,
            result.entry == Immediate || result.entry == Walking,
            result.entry == Walking,
            result.entry == Ladder,
            result.entry == Passage,
            result.stop_camera,
            result.restore_facing};
}
