#pragma once

#include <bof3/assets/schema/types.hpp>
#include <bof3/assets/schema/walk_cells.hpp>
#include <bof3/systems/field/walk_steering.hpp>

namespace bof3 {

// Choose terrain for one attempt. A sample can move the actor, so only the
// original heading and target survive across probes.
struct WalkDispatch {
    using Axis = WalkSteering::Axis;
    using Facing = WalkStep::Facing;
    using Terrain = WalkStep::Terrain;
    using Cell = WalkCells::Cell;
    using Kind = WalkCells::Kind;

    enum class Row : u8 { Corner, Leading, Offset, Spread };
    enum class Slot : u8 { Center, First, Second, Middle, RawX, RawY };
    enum class Height : u8 { Crossing, Offset, Forward, Reverse };
    struct Target {
        i32 x, y;
    };
    struct Actor {
        Facing facing;
        bool wide, bypass, offset_x, offset_y, world_map;
    };
    struct Effects {
        Actor (*read)();
        Target (*fill)(bool);
        void (*stage)(bool, Row, Axis);
        Cell (*cell)(Slot);
        Terrain (*exit)(Slot);
        void (*face)(Facing);
        void (*snap)(Axis);
        bool (*resolve)(bool);
        bool (*avoid)(Axis, bool, Facing, Cell);
        bool (*high)(Target, Axis, Height);
        void (*redirect)(Target);
    };

    static constexpr Axis Across(Axis axis) noexcept {
        return axis == Axis::Horizontal ? Axis::Vertical : Axis::Horizontal;
    }
    static constexpr bool IsHorizontal(Facing facing) noexcept {
        return facing == Facing::East || facing == Facing::West;
    }
    static constexpr bool Blocked(Cell cell) noexcept { return cell.kind == Kind::Blocked || cell.kind == Kind::Layer; }

    static bool CornerExit(const Effects& fx, Actor start, Facing current_facing, Terrain& out);
    static bool CornerDiagonalBlocked(const Effects& fx, Target target);
    static Terrain Corner(const Effects& fx, Actor start, Target target);
    static Terrain Leading(const Effects& fx, bool wide, Axis axis, Target target);
    static Terrain Slide(const Effects& fx, bool wide, Axis axis, Target target);
    static bool Obstructed(const Effects& fx, bool wide, Axis axis, Cell cell, Facing negative);
    static Terrain Offset(const Effects& fx, bool wide, Axis axis, Target target);
    static Terrain Choose(const Effects& fx);
    decltype(&Choose) dispatch{Choose};

    enum class Phase : u8 { Impact, Blink };
    struct FloorEffects {
        Facing (*prepare)();
        Terrain (*probe)(Facing);
        i32 (*occupied)();
        void (*clear)(i32 cancel);
        void (*begin)();
        u32 (*debit)();
        void (*move)();
        void (*apply)();
        void (*flash)(Facing, u32);
        u32 (*moving)();
        u32 (*remaining)();
        void (*display)(u32 remaining, i32 hidden, i32 finished);
    };

    // The initial knockback spends a tick before moving. Later ticks move
    // first and expire velocity only after the final movement callback.
    static void Impact(const FloorEffects& fx, u32 ticks);
    static void React(Phase phase, u32 ticks, const FloorEffects& fx);
    static constexpr u32 kDefaultBlinkTicks = 8u;
    u32 blink_ticks{kDefaultBlinkTicks};
    decltype(&React) damage{React};
};

} // namespace bof3
