#pragma once

#include <bof3/assets/schema/types.hpp>
#include <bof3/assets/schema/walk_cells.hpp>
#include <bof3/systems/field/walk_steering.hpp>

#include <initializer_list>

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

    static bool CornerExit(const Effects& fx, Actor start, Facing current_facing, Terrain& out) {
        const bool vertical_exit = fx.cell(Slot::First).kind == Kind::Exit;
        const bool horizontal_exit = fx.cell(Slot::Second).kind == Kind::Exit;
        if (vertical_exit && (current_facing == Facing::North || current_facing == Facing::South)) {
            out = fx.exit(Slot::First);
            return true;
        }
        if (horizontal_exit && IsHorizontal(current_facing)) {
            out = fx.exit(Slot::Second);
            return true;
        }
        if (vertical_exit || horizontal_exit) {
            fx.face(start.facing);
            fx.snap(vertical_exit ? Axis::Vertical : Axis::Horizontal);
            out = fx.exit(vertical_exit ? Slot::First : Slot::Second);
            return true;
        }
        return false;
    }

    static bool CornerDiagonalBlocked(const Effects& fx, Target target) {
        using enum Axis;
        for (const auto axis : {Horizontal, Vertical}) {
            if (!WalkSteering::Diagonal(fx.read().facing)) break;
            if (fx.high(target, axis, Height::Crossing)) {
                fx.snap(Across(axis));
                return true;
            }
        }
        return false;
    }

    static Terrain Corner(const Effects& fx, Actor start, Target target) {
        using enum Axis;
        fx.stage(start.wide, Row::Corner, Horizontal);
        if (fx.cell(Slot::Center).kind == Kind::Ladder) return Terrain::Jump;
        if (start.wide) {
            for (const auto side : {Slot::First, Slot::Second}) {
                if (fx.cell(side).kind != Kind::Ledge) continue;
                fx.snap(side == Slot::First ? Vertical : Horizontal);
                return Terrain::Climb;
            }
        }
        if (fx.resolve(start.wide)) return Terrain::Wall;
        const auto actor = fx.read();
        if (Terrain exited{}; (start.wide || !actor.world_map) && CornerExit(fx, start, actor.facing, exited))
            return exited;
        if (start.wide) {
            fx.redirect(target);
        } else if (CornerDiagonalBlocked(fx, target)) {
            return Terrain::Open;
        }
        return Terrain::Step;
    }

    static Terrain Leading(const Effects& fx, bool wide, Axis axis, Target target) {
        fx.stage(wide, Row::Leading, axis);
        const auto cell = fx.cell(Slot::Center);
        if (cell.kind == Kind::Ladder) return Terrain::Jump;
        if (wide && cell.kind == Kind::Ledge) return Terrain::Climb;
        if (cell.kind == Kind::Blocked || (wide && cell.kind == Kind::Layer)) return Terrain::Wall;
        if (cell.kind == Kind::Exit) return fx.exit(Slot::Center);
        if (wide && fx.high(target, Across(axis), Height::Forward)) return Terrain::Wall;
        return Terrain::Step;
    }

    static Terrain Slide(const Effects& fx, bool wide, Axis axis, Target target) {
        fx.stage(wide, Row::Offset, axis);
        const auto cell = fx.cell(Slot::Center);
        if (cell.kind == Kind::Ladder && (wide || axis == Axis::Horizontal)) return Terrain::Jump;
        if (!wide && cell.kind == Kind::Ledge) {
            fx.snap(axis);
            return Terrain::Climb;
        }
        const auto side = Across(axis);
        if (Blocked(cell)) fx.snap(side);
        if (fx.cell(Slot::Center).kind == Kind::Exit) {
            if (WalkSteering::Diagonal(fx.read().facing)) fx.snap(axis);
            return fx.exit(Slot::Center);
        }
        if (wide) {
            for (const auto probe : {Height::Forward, Height::Reverse}) {
                if (!WalkSteering::Diagonal(fx.read().facing)) break;
                if (fx.high(target, side, probe)) fx.snap(side);
            }
        }
        return Terrain::Step;
    }

    static bool Obstructed(const Effects& fx, bool wide, Axis axis, Cell cell, Facing negative) {
        const auto positive = WalkSteering::Opposite(negative);
        if (wide) {
            const auto middle = axis == Axis::Horizontal ? Slot::RawX : Slot::RawY;
            if (cell.kind == Kind::Layer && fx.cell(middle).kind == Kind::Layer) return true;
            if (fx.cell(Slot::Middle).kind == Kind::Blocked || fx.avoid(axis, true, negative, {Kind::Blocked}))
                return true;
            constexpr Cell kPassage{Kind::Exit, WalkCells::Passage};
            return fx.avoid(axis, true, fx.cell(Slot::Middle) == kPassage ? positive : negative, kPassage);
        }
        if (cell.kind == Kind::Layer) return true;
        if (fx.avoid(axis, false, positive, {Kind::Blocked}) || fx.avoid(axis, false, positive, {Kind::Ledge}))
            return true;
        for (const auto variant : {WalkCells::Edge, WalkCells::Door, WalkCells::Passage, WalkCells::LadderEntry}) {
            if (fx.avoid(axis, false, negative, {Kind::Exit, variant})) return true;
        }
        return false;
    }

    static Terrain Offset(const Effects& fx, bool wide, Axis axis, Target target) {
        fx.stage(wide, wide ? Row::Spread : Row::Offset, axis);
        const auto cell = fx.cell(Slot::Center);
        if (cell.kind == Kind::Ladder) return Terrain::Jump;
        if (cell.kind == Kind::Ledge) return Terrain::Climb;
        const auto negative = axis == Axis::Horizontal ? Facing::North : Facing::West;
        if (Blocked(cell)) {
            if (Obstructed(fx, wide, axis, cell, negative)) return Terrain::Wall;
            if (!wide) return axis == Axis::Horizontal ? Terrain::Step : Terrain::Open;
        }
        if (fx.cell(Slot::Center).kind == Kind::Exit) return fx.exit(Slot::Center);
        const auto side = Across(axis);
        if (fx.high(target, side, wide ? Height::Forward : Height::Offset))
            fx.face(negative);
        else if (wide && fx.high(target, side, Height::Reverse))
            fx.face(WalkSteering::Opposite(negative));
        else
            return Terrain::Step;
        return Terrain::Open;
    }

    static Terrain Choose(const Effects& fx) {
        const auto start = fx.read();
        const bool wide = start.wide;
        if (start.bypass || (start.offset_x != wide && start.offset_y != wide)) return Terrain::Open;
        if (start.facing >= Facing::None) return Terrain::Wall;
        const auto target = fx.fill(wide);
        const auto actor = fx.read();
        const bool diagonal = WalkSteering::Diagonal(actor.facing);
        const auto travel = IsHorizontal(actor.facing) ? Axis::Horizontal : Axis::Vertical;
        if (actor.offset_x == wide && actor.offset_y == wide)
            return diagonal ? Corner(fx, start, target) : Leading(fx, wide, travel, target);

        const bool along_x = actor.offset_x && !actor.offset_y;
        const auto axis = along_x == wide ? Axis::Horizontal : Axis::Vertical;
        if (diagonal) return Slide(fx, wide, axis, target);
        if (travel != axis) return Terrain::Step;
        return Offset(fx, wide, axis, target);
    }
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
    static void Impact(const FloorEffects& fx, u32 ticks) {
        const auto saved = fx.prepare();
        const auto terrain = fx.probe(WalkSteering::Opposite(saved));
        if (terrain != Terrain::Open && terrain != Terrain::Step)
            fx.clear(false);
        else if (fx.occupied())
            fx.clear(true);
        else {
            fx.begin();
            fx.debit();
            fx.move();
        }
        fx.apply();
        fx.flash(saved, ticks);
    }

    static void React(Phase phase, u32 ticks, const FloorEffects& fx) {
        if (phase == Phase::Impact) {
            Impact(fx, ticks);
            return;
        }
        if (fx.moving()) {
            fx.move();
            if (!fx.debit()) fx.clear(false);
        }
        const u32 remaining = fx.remaining();
        if (remaining)
            fx.display(remaining - 1, remaining % 2 != 0, false);
        else
            fx.display(0, false, true);
    }
    static constexpr u32 kDefaultBlinkTicks = 8u;
    u32 blink_ticks{kDefaultBlinkTicks};
    decltype(&React) damage{React};
};

} // namespace bof3
