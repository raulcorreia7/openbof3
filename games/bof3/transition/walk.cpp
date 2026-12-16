#include <bof3/field_controls.hpp>

#include "session_field.h"
#include "session_walk.h"
#include "walk_cells.h"
#include "walk_dispatch.h"

#include <array>
#include <cmath>
#include <cstdint>
#include <limits>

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
                                        if (ticks > std::numeric_limits<unsigned char>::max() ||
                                            distance > static_cast<unsigned>(std::numeric_limits<int>::max()))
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

namespace {
bool representable(double value) {
    return std::isfinite(value) && value >= std::numeric_limits<int>::min() && value <= std::numeric_limits<int>::max();
}
} // namespace

WalkSpeed session_walk_velocity(unsigned facing, unsigned rate, int wide, int dx, int dy) {
    constexpr double scale = 65536.;
    const auto& field = session_field_controls();
    const auto plan = field.velocity.plan(field.walk.rules, static_cast<Step::Facing>(facing), rate, wide != 0,
                                          dx / scale, dy / scale);
    const auto x = plan.dx * scale;
    const auto y = plan.dy * scale;
    if (!plan.ticks || plan.ticks > std::numeric_limits<unsigned char>::max() || !representable(x) || !representable(y))
        return {};
    return {static_cast<int>(x), static_cast<int>(y), plan.ticks};
}

int session_walk_scroll(int leader, int locked) {
    return session_field_controls().velocity.scroll(leader != 0, locked != 0);
}

int session_walk_rise(int delta, unsigned ticks) {
    // The actor record stores a whole vertical displacement, truncated toward zero.
    const auto rise = session_field_controls().velocity.rise(delta, ticks);
    return representable(rise) ? static_cast<int>(rise) : 0;
}

int session_walk_retry(int delta) {
    const auto& velocity = session_field_controls().velocity;
    return velocity.retry(delta, velocity.retry_rise);
}

namespace {
using Cells = bof3::WalkCells;
using Kind = Cells::Kind;

// A classified sample has stricter meanings than an authored map tile.
// Ledge and ladder samples are exact codes. Only layers and exits retain variants.
enum : std::uint8_t { Blocked = 0x10, Layer = 0x20, Ledge = 0x70, Exit = 0xa0, Ladder = 0xb0, Missing = 0xff };
constexpr unsigned family = 0xf0;
constexpr unsigned variant = 0x0f;

constexpr Cells::Cell decode_walk_cell(unsigned code) noexcept {
    if (code == Missing) return {Kind::Blocked};
    if (code == Ledge) return {Kind::Ledge};
    if (code == Ladder) return {Kind::Ladder};
    if ((code & family) == Layer) return {Kind::Layer, code & variant};
    if ((code & family) == Exit) return {Kind::Exit, code & variant};
    return {Kind::Floor};
}

constexpr unsigned encode_walk_cell(Cells::Cell result) noexcept {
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

unsigned walk_cells(const unsigned char* scratch, unsigned size, const unsigned char* slots, unsigned count, int wide,
                    int straight) {
    std::array<Cells::Cell, 5> samples;
    if (count > samples.size()) return Blocked;
    unsigned n = 0;
    while (n < count && slots[n]) {
        if (slots[n] >= size) return Blocked;
        samples[n] = decode_walk_cell(scratch[slots[n]]);
        ++n;
    }
    const auto width = wide ? Cells::Width::Wide : Cells::Width::Single;
    return encode_walk_cell(session_field_controls().cells.evaluate(std::span{samples}.first(n), width, straight != 0));
}

unsigned walk_cell_action(unsigned cell) {
    return static_cast<unsigned>(session_field_controls().cells.action(cell & variant));
}

unsigned walk_blocked_facing(unsigned center, unsigned horizontal, unsigned vertical) {
    using Turn = Cells::Turn;
    static_assert(static_cast<unsigned>(Turn::Keep) == WALK_KEEP && static_cast<unsigned>(Turn::Stop) == WALK_STOP &&
                  static_cast<unsigned>(Turn::SnapHorizontal) == WALK_HORIZONTAL &&
                  static_cast<unsigned>(Turn::SnapVertical) == WALK_VERTICAL &&
                  static_cast<unsigned>(Turn::Clockwise) == WALK_CLOCKWISE);
    const auto blocked = [](unsigned code) { return code == Blocked || code == Layer; };
    return static_cast<unsigned>(
        session_field_controls().cells.resolve(blocked(center), blocked(horizontal), blocked(vertical)));
}

namespace {
using Steering = bof3::WalkSteering;
using Facing = Steering::Facing;

WalkSpan project_span(Steering::Segment path) {
    return {static_cast<short>(path.from.x), static_cast<short>(path.from.y), static_cast<short>(path.to.x),
            static_cast<short>(path.to.y)};
}
} // namespace

unsigned session_walk_turn(unsigned current, unsigned first, unsigned second, unsigned target) {
    const auto turn = session_field_controls().steering.turn;
    return static_cast<unsigned>(turn(static_cast<Facing>(current), static_cast<Facing>(first),
                                      static_cast<Facing>(second), static_cast<Facing>(target)));
}

WalkHeading session_walk_avoid(unsigned current, unsigned target, int first, int second) {
    const auto avoid = session_field_controls().steering.avoid;
    const auto choice = avoid(static_cast<Facing>(current), static_cast<Facing>(target), first != 0, second != 0);
    return {static_cast<unsigned>(choice.facing), choice.blocked};
}

WalkProbe session_walk_edge(int x, int y, int ahead_x, int ahead_y, unsigned facing, unsigned index) {
    const auto edge =
        session_field_controls().steering.edge({x, y}, {ahead_x, ahead_y}, static_cast<Facing>(facing), index);
    return {project_span(edge.span), edge.axis == Steering::Axis::Horizontal};
}

WalkSpan session_walk_sample(int x, int y, WalkSpan path, int wide, unsigned index) {
    return project_span(
        session_field_controls().steering.sample({x, y}, {{path.x0, path.y0}, {path.x1, path.y1}}, wide != 0, index));
}

namespace {
using Surface = Cells::Surface;
enum : std::uint8_t {
    Gate = 0x11,
    Counter = 0x30,
    Wall = 0x40,
    Examine = 0x50,
    LowObject = 0x52,
    Hazard = 0x80,
    Threshold = 0xc0,
    Prop = 0xf0
};

constexpr Surface walk_surface(unsigned code) noexcept {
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

constexpr Cells::Cell walk_approach(unsigned code) noexcept {
    if ((code & family) == Ladder) return {Kind::Ladder, code & variant};
    if (code == Threshold) return {Kind::Threshold};
    return decode_walk_cell(code);
}

constexpr unsigned walk_sample_code(Cells::Result result, unsigned cell) noexcept {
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
        return Exit | static_cast<unsigned>(Cells::Door);
    default:
        return Missing;
    }
}
} // namespace

WalkSample walk_sample(unsigned cell, unsigned approach, unsigned facing, int follower, int world_map, int gate_open) {
    const auto plan = session_field_controls().cells.sample({walk_surface(cell), cell & variant,
                                                             walk_approach(approach), static_cast<Step::Facing>(facing),
                                                             follower != 0, world_map != 0, gate_open != 0});
    return {walk_sample_code(plan.result, cell), plan.check != Cells::Check::None, plan.check == Cells::Check::Drop};
}

int walk_step_high(int step, int height) {
    return step && height > session_field_controls().walk.rules.max_step;
}

unsigned session_walk_terrain(void) {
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
            constexpr unsigned slots[] = {8, 9, 10, 11, 2, 4};
            const auto code = walk_cell(slots[static_cast<unsigned>(slot)]);
            if (code == Blocked) return Cells::Cell{Kind::Blocked};
            return decode_walk_cell(code);
        },
        [](Slot slot) { return static_cast<Step::Terrain>(walk_exit(8 + static_cast<unsigned>(slot))); },
        [](Step::Facing facing) { walk_face(static_cast<unsigned>(facing)); },
        [](Axis axis) { walk_snap(axis == Axis::Horizontal); },
        [](bool wide) { return walk_resolve(wide) != 0; },
        [](Axis axis, bool wide, Step::Facing facing, Cells::Cell match) {
            const auto code =
                !wide && match.kind == Kind::Blocked ? static_cast<unsigned>(Missing) : encode_walk_cell(match);
            return walk_avoid(axis == Axis::Horizontal, wide, static_cast<unsigned>(facing), code) != 0;
        },
        [](Policy::Target goal, Axis axis, Height probe) {
            const int offset = (probe == Height::Forward) - (probe == Height::Reverse);
            return walk_high({goal.x, goal.y}, axis == Axis::Horizontal, offset, probe == Height::Offset) != 0;
        },
        [](Policy::Target goal) { walk_redirect({goal.x, goal.y}); }};
    const auto dispatch = session_field_controls().movement.dispatch;
    return static_cast<unsigned>(dispatch(effects));
}

void session_floor_reaction(int blinking) {
    using Policy = bof3::WalkDispatch;
    constexpr Policy::FloorEffects effects{
        [] { return static_cast<Step::Facing>(floor_prepare()); },
        [](Step::Facing facing) { return static_cast<Step::Terrain>(floor_probe(static_cast<unsigned>(facing))); },
        floor_occupied,
        floor_clear,
        floor_begin,
        floor_debit,
        floor_move,
        floor_apply,
        [](Step::Facing facing, unsigned ticks) { floor_flash(static_cast<unsigned>(facing), ticks); },
        floor_moving,
        floor_remaining,
        floor_display};
    const auto movement = session_field_controls().movement;
    movement.damage(blinking ? Policy::Phase::Blink : Policy::Phase::Impact, movement.blink_ticks, effects);
}
