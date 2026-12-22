#include <bof3/field_controls.hpp>
#include <bof3/types.hpp>

#include "session_field.h"
#include "session_walk.h"
#include "walk_dispatch.h"

#include <cmath>
#include <limits>

using Step = bof3::WalkStep;

bof3::i32 session_walk_hook(bof3::i32 x, bof3::i32 y, WalkHook scenario, WalkHook fallback) {
    return session_field_controls().walk.test(x, y, scenario, fallback);
}

WalkDecision session_walk(bof3::u32 terrain, bof3::u32 facing, bof3::u32 rate, bof3::i32 wide, bof3::i32 camera) {
    // The original hooks may suspend. Never borrow the world's controls across a dispatch.
    const auto walk = session_field_controls().walk;
    const Step::Attempt attempt{static_cast<Step::Terrain>(terrain), static_cast<Step::Facing>(facing), rate, wide != 0,
                                camera != 0};
    constexpr Step::Effects effects{[](bof3::u32 ticks, bof3::u32 distance, bool skip) {
                                        if (ticks > std::numeric_limits<bof3::u8>::max() ||
                                            distance > static_cast<bof3::u32>(std::numeric_limits<bof3::i32>::max()))
                                            return Step::Hit::Blocked;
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
    const auto action = result.action == Step::Action::Interrupted ? 255u : static_cast<bof3::u32>(result.action);
    using enum Step::Entry;
    return {action,
            result.entry == Immediate || result.entry == Walking,
            result.entry == Walking,
            result.entry == Ladder,
            result.entry == Passage,
            result.stop_camera,
            result.restore_facing};
}

namespace {
bool representable(bof3::f64 value) {
    return std::isfinite(value) && value >= std::numeric_limits<bof3::i32>::min() &&
           value <= std::numeric_limits<bof3::i32>::max();
}
} // namespace

WalkSpeed session_walk_velocity(bof3::u32 facing, bof3::u32 rate, bof3::i32 wide, bof3::i32 dx, bof3::i32 dy) {
    constexpr bof3::f64 scale = 65536.;
    const auto& field = session_field_controls();
    const auto plan = field.velocity.plan(field.walk.rules, static_cast<Step::Facing>(facing), rate, wide != 0,
                                          dx / scale, dy / scale);
    const auto x = plan.dx * scale;
    const auto y = plan.dy * scale;
    if (!plan.ticks || plan.ticks > std::numeric_limits<bof3::u8>::max() || !representable(x) || !representable(y))
        return {};
    return {static_cast<bof3::i32>(x), static_cast<bof3::i32>(y), plan.ticks};
}

bof3::i32 session_walk_scroll(bof3::i32 leader, bof3::i32 locked) {
    return session_field_controls().velocity.scroll(leader != 0, locked != 0);
}

bof3::i32 session_walk_rise(bof3::i32 delta, bof3::u32 ticks) {
    // The actor record stores a whole vertical displacement, truncated toward zero.
    const auto rise = session_field_controls().velocity.rise(delta, ticks);
    return representable(rise) ? static_cast<bof3::i32>(rise) : 0;
}

bof3::i32 session_walk_retry(bof3::i32 delta) {
    const auto& velocity = session_field_controls().velocity;
    return velocity.retry(delta, velocity.retry_rise);
}

namespace {
using Steering = bof3::WalkSteering;
using Facing = Steering::Facing;

WalkSpan project_span(Steering::Segment path) {
    return {static_cast<bof3::i16>(path.from.x), static_cast<bof3::i16>(path.from.y), static_cast<bof3::i16>(path.to.x),
            static_cast<bof3::i16>(path.to.y)};
}
} // namespace

bof3::u32 session_walk_turn(bof3::u32 current, bof3::u32 first, bof3::u32 second, bof3::u32 target) {
    const auto turn = session_field_controls().steering.turn;
    return static_cast<bof3::u32>(turn(static_cast<Facing>(current), static_cast<Facing>(first),
                                       static_cast<Facing>(second), static_cast<Facing>(target)));
}

WalkHeading session_walk_avoid(bof3::u32 current, bof3::u32 target, bof3::i32 first, bof3::i32 second) {
    const auto avoid = session_field_controls().steering.avoid;
    const auto choice = avoid(static_cast<Facing>(current), static_cast<Facing>(target), first != 0, second != 0);
    return {static_cast<bof3::u32>(choice.facing), choice.blocked};
}

WalkProbe session_walk_edge(bof3::i32 x, bof3::i32 y, bof3::i32 ahead_x, bof3::i32 ahead_y, bof3::u32 facing,
                            bof3::u32 index) {
    const auto edge =
        session_field_controls().steering.edge({x, y}, {ahead_x, ahead_y}, static_cast<Facing>(facing), index);
    return {project_span(edge.span), edge.axis == Steering::Axis::Horizontal};
}

WalkSpan session_walk_sample(bof3::i32 x, bof3::i32 y, WalkSpan path, bof3::i32 wide, bof3::u32 index) {
    return project_span(
        session_field_controls().steering.sample({x, y}, {{path.x0, path.y0}, {path.x1, path.y1}}, wide != 0, index));
}

void session_floor_reaction(bof3::i32 blinking) {
    using Policy = bof3::WalkDispatch;
    constexpr Policy::FloorEffects effects{
        [] { return static_cast<Step::Facing>(floor_prepare()); },
        [](Step::Facing facing) { return static_cast<Step::Terrain>(floor_probe(static_cast<bof3::u32>(facing))); },
        floor_occupied,
        floor_clear,
        floor_begin,
        floor_debit,
        floor_move,
        floor_apply,
        [](Step::Facing facing, bof3::u32 ticks) { floor_flash(static_cast<bof3::u32>(facing), ticks); },
        floor_moving,
        floor_remaining,
        floor_display};
    const auto movement = session_field_controls().movement;
    movement.damage(blinking ? Policy::Phase::Blink : Policy::Phase::Impact, movement.blink_ticks, effects);
}
