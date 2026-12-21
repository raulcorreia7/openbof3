#include <bof3/field_controls.hpp>
#include <bof3/types.hpp>

#include "session_field.h"
#include "session_walk.h"
#include "walk_cells.h"
#include "walk_dispatch.h"

#include <array>
#include <cmath>
#include <limits>

using bof3::u8;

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
using Cells = bof3::WalkCells;
using Kind = Cells::Kind;

// A classified sample has stricter meanings than an authored map tile.
// Ledge and ladder samples are exact codes. Only layers and exits retain variants.
enum : u8 { Blocked = 0x10, Layer = 0x20, Ledge = 0x70, Exit = 0xa0, Ladder = 0xb0, Missing = 0xff };
constexpr bof3::u32 family = 0xf0;
constexpr bof3::u32 variant = 0x0f;

constexpr Cells::Cell decode_walk_cell(bof3::u32 code) noexcept {
    if (code == Missing) return {Kind::Blocked};
    if (code == Ledge) return {Kind::Ledge};
    if (code == Ladder) return {Kind::Ladder};
    if ((code & family) == Layer) return {Kind::Layer, code & variant};
    if ((code & family) == Exit) return {Kind::Exit, code & variant};
    return {Kind::Floor};
}

constexpr bof3::u32 encode_walk_cell(Cells::Cell result) noexcept {
    switch (result.kind) {
    case Kind::Floor:
        return 0;
    case Kind::Layer:
        return Layer;
    case Kind::Ledge:
        return Ledge;
    case Kind::Ladder:
        return Ladder;
    case Kind::Exit:
        if (result.variant > variant) return Blocked;
        return Exit | result.variant;
    default:
        return Blocked;
    }
}
} // namespace

bof3::u32 walk_cells(const bof3::u8* scratch, bof3::u32 size, const bof3::u8* slots, bof3::u32 count, bof3::i32 wide,
                     bof3::i32 straight) {
    std::array<Cells::Cell, 5> samples;
    if (count > samples.size()) return Blocked;
    bof3::u32 n = 0;
    while (n < count && slots[n]) {
        if (slots[n] >= size) return Blocked;
        samples[n] = decode_walk_cell(scratch[slots[n]]);
        ++n;
    }
    const auto width = wide ? Cells::Width::Wide : Cells::Width::Single;
    return encode_walk_cell(session_field_controls().cells.evaluate(std::span{samples}.first(n), width, straight != 0));
}

bof3::u32 walk_cell_action(bof3::u32 cell) {
    return static_cast<bof3::u32>(session_field_controls().cells.action(cell & variant));
}

bof3::u32 walk_blocked_facing(bof3::u32 center, bof3::u32 horizontal, bof3::u32 vertical) {
    using Turn = Cells::Turn;
    static_assert(static_cast<bof3::u32>(Turn::Keep) == WALK_KEEP && static_cast<bof3::u32>(Turn::Stop) == WALK_STOP &&
                  static_cast<bof3::u32>(Turn::SnapHorizontal) == WALK_HORIZONTAL &&
                  static_cast<bof3::u32>(Turn::SnapVertical) == WALK_VERTICAL &&
                  static_cast<bof3::u32>(Turn::Clockwise) == WALK_CLOCKWISE);
    const auto blocked = [](bof3::u32 code) { return code == Blocked || code == Layer; };
    return static_cast<bof3::u32>(
        session_field_controls().cells.resolve(blocked(center), blocked(horizontal), blocked(vertical)));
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

namespace {
using Surface = Cells::Surface;
enum : u8 {
    Gate = 0x11,
    Counter = 0x30,
    Wall = 0x40,
    Examine = 0x50,
    LowObject = 0x52,
    Hazard = 0x80,
    Threshold = 0xc0,
    Prop = 0xf0
};

constexpr Surface walk_surface(bof3::u32 code) noexcept {
    switch (code & family) {
    case Blocked:
        return code == Gate ? Surface::Gate : Surface::Obstacle;
    case Layer:
        return Surface::Layer;
    case Examine:
        return code == LowObject ? Surface::Examine : Surface::Obstacle;
    case Counter:
    case Wall:
    case Prop:
        return Surface::Obstacle;
    case Ledge:
        return Surface::Ledge;
    case Hazard:
        return Surface::Hazard;
    case Exit:
        return Surface::Exit;
    default:
        return Surface::Floor;
    }
}

constexpr Cells::Cell walk_approach(bof3::u32 code) noexcept {
    if ((code & family) == Ladder) return {Kind::Ladder, code & variant};
    if (code == Threshold) return {Kind::Threshold};
    return decode_walk_cell(code);
}

constexpr bof3::u32 walk_sample_code(Cells::Result result, bof3::u32 cell) noexcept {
    using Result = Cells::Result;
    switch (result) {
    case Result::Open:
        return 0;
    case Result::Keep:
        return cell;
    case Result::Layer:
        return Layer | (cell & 1u);
    case Result::Ladder:
        return Ladder;
    case Result::Door:
        return Exit | static_cast<bof3::u32>(Cells::Door);
    default:
        return Missing;
    }
}
} // namespace

WalkSample walk_sample(bof3::u32 cell, bof3::u32 approach, bof3::u32 facing, bof3::i32 follower, bof3::i32 world_map,
                       bof3::i32 gate_open) {
    const auto plan = session_field_controls().cells.sample({walk_surface(cell), cell & variant,
                                                             walk_approach(approach), static_cast<Step::Facing>(facing),
                                                             follower != 0, world_map != 0, gate_open != 0});
    return {walk_sample_code(plan.result, cell), plan.check != Cells::Check::None, plan.check == Cells::Check::Drop};
}

bof3::i32 walk_step_high(bof3::i32 step, bof3::i32 height) {
    return step && height > session_field_controls().walk.rules.max_step;
}

bof3::u32 session_walk_terrain(void) {
    using Policy = bof3::WalkDispatch;
    using Axis = Policy::Axis;
    using Row = Policy::Row;
    using Height = Policy::Height;
    using Slot = Policy::Slot;
    constexpr Policy::Effects effects{
        [] {
            const auto view = walk_actor();
            return Policy::Actor{static_cast<Step::Facing>(view.facing),
                                 view.wide != 0,
                                 view.bypass != 0,
                                 view.offset_x != 0,
                                 view.offset_y != 0,
                                 view.world_map != 0};
        },
        [](bool wide) {
            const auto goal = walk_fill(wide);
            return Policy::Target{goal.x, goal.y};
        },
        [](bool wide, Row row, Axis axis) {
            walk_stage(wide, row == Row::Corner, row == Row::Leading, row == Row::Spread, axis == Axis::Horizontal);
        },
        [](Slot slot) {
            constexpr bof3::u32 slots[] = {8, 9, 10, 11, 2, 4};
            const auto code = walk_cell(slots[static_cast<bof3::u32>(slot)]);
            if (code == Blocked) return Cells::Cell{Kind::Blocked};
            return decode_walk_cell(code);
        },
        [](Slot slot) { return static_cast<Step::Terrain>(walk_exit(8 + static_cast<bof3::u32>(slot))); },
        [](Step::Facing facing) { walk_face(static_cast<bof3::u32>(facing)); },
        [](Axis axis) { walk_snap(axis == Axis::Horizontal); },
        [](bool wide) { return walk_resolve(wide) != 0; },
        [](Axis axis, bool wide, Step::Facing facing, Cells::Cell match) {
            const auto code =
                !wide && match.kind == Kind::Blocked ? static_cast<bof3::u32>(Missing) : encode_walk_cell(match);
            return walk_avoid(axis == Axis::Horizontal, wide, static_cast<bof3::u32>(facing), code) != 0;
        },
        [](Policy::Target goal, Axis axis, Height probe) {
            const bof3::i32 offset = (probe == Height::Forward) - (probe == Height::Reverse);
            return walk_high({goal.x, goal.y}, axis == Axis::Horizontal, offset, probe == Height::Offset) != 0;
        },
        [](Policy::Target goal) { walk_redirect({goal.x, goal.y}); }};
    const auto dispatch = session_field_controls().movement.dispatch;
    return static_cast<bof3::u32>(dispatch(effects));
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
