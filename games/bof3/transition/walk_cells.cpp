#include "walk_cells.h"

#include <bof3/field_controls.hpp>
#include <bof3/types.hpp>

#include "session_field.h"
#include "session_walk.h"
#include "walk_dispatch.h"

#include <array>

using bof3::u8;

using Step = bof3::WalkStep;

namespace {

using Cells = bof3::WalkCells;
using Kind = Cells::Kind;
using Surface = Cells::Surface;

// A classified sample has stricter meanings than an authored map tile.
// Ledge and ladder samples are exact codes. Only layers and exits retain variants.
enum : u8 {
    Blocked = 0x10,
    Gate = 0x11,
    Layer = 0x20,
    Counter = 0x30,
    Wall = 0x40,
    Examine = 0x50,
    LowObject = 0x52,
    Ledge = 0x70,
    Hazard = 0x80,
    Exit = 0xa0,
    Ladder = 0xb0,
    Threshold = 0xc0,
    Prop = 0xf0,
    Missing = 0xff
};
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
