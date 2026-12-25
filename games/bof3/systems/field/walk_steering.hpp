#pragma once

#include <bof3/assets/schema/types.hpp>
#include <bof3/systems/field/walk_step.hpp>

#include <span>

namespace bof3 {

// A diagonal approach can slide along the unobstructed axis. A cardinal
// approach keeps its heading, even when both neighbouring heights differ.
struct WalkSteering {
    using Facing = WalkStep::Facing;
    struct Point {
        i64 x, y;
    };
    struct Segment {
        Point from, to;
    };
    enum class Axis : u8 { Horizontal, Vertical };
    struct Edge {
        Segment span{};
        Axis axis{};
    };
    struct Choice {
        Facing facing;
        bool blocked;
    };

    [[nodiscard]] static constexpr Facing Opposite(Facing facing) noexcept {
        constexpr auto kHeadings = static_cast<u32>(Facing::None);
        if (facing >= Facing::None) return Facing::None;
        return static_cast<Facing>((static_cast<u32>(facing) + kHeadings / 2) % kHeadings);
    }

    [[nodiscard]] static constexpr bool Diagonal(Facing facing) noexcept {
        return facing == Facing::NorthEast || facing == Facing::NorthWest || facing == Facing::SouthEast ||
               facing == Facing::SouthWest;
    }

    Facing (*turn)(Facing, Facing, Facing, Facing) noexcept = [](Facing current, Facing first, Facing second,
                                                                 Facing target) noexcept {
        if (!Diagonal(current)) return current;
        return current == first || current == second ? target : Opposite(target);
    };
    Choice (*avoid)(Facing, Facing, bool, bool) noexcept = [](Facing current, Facing target, bool first,
                                                              bool second) noexcept {
        if (first == second) return Choice{current, first};
        return Choice{first ? target : Opposite(target), false};
    };

    // Sample one edge at a time. A height probe can change the next origin or heading.
    Edge (*edge)(Point, Point, Facing, u32) noexcept = [](Point actor, Point goal, Facing facing, u32 index) noexcept {
        const auto across = [goal](i64 a, i64 b) { return Edge{{{a, goal.y}, {b, goal.y}}, Axis::Horizontal}; };
        const auto along = [goal](i64 a, i64 b) { return Edge{{{goal.x, a}, {goal.x, b}}, Axis::Vertical}; };
        switch (index) {
        case 0:
            return along(actor.y, actor.y + 1);
        case 1:
            return facing == Facing::SouthEast || facing == Facing::SouthWest ? along(goal.y, actor.y + 1)
                                                                              : along(actor.y, goal.y);
        case 2:
            return across(actor.x, actor.x + 1);
        default:
            return across(facing == Facing::NorthWest || facing == Facing::SouthWest ? actor.x : actor.x + 1, goal.x);
        }
    };

    // Centre, near edges, then outer edges. Wide actors also need the reverse sides.
    Segment (*sample)(Point, Segment, bool, u32) noexcept = [](Point actor, Segment path, bool wide,
                                                               u32 index) noexcept {
        if (!index) return path;
        struct Side {
            Axis axis{};
            i32 offset{};
        };
        // Each read may shift the origin of the next one.
        using enum Axis;
        constexpr Side kNarrowEdges[] = {{Vertical, 0}, {Horizontal, 0}, {Vertical, 1}, {Horizontal, 1}};
        constexpr Side kWideEdges[] = {{Horizontal, 0}, {Horizontal, 1},  {Vertical, 0},
                                       {Vertical, 1},   {Horizontal, -1}, {Vertical, -1}};
        const auto sides = wide ? std::span<const Side>{kWideEdges} : std::span<const Side>{kNarrowEdges};
        if (index > sides.size()) return path;
        const auto side = sides[index - 1];
        if (side.axis == Vertical) {
            const auto x = actor.x + side.offset;
            return Segment{{x, path.from.y}, {x, path.to.y}};
        }
        const auto y = actor.y + side.offset;
        return Segment{{path.from.x, y}, {path.to.x, y}};
    };
    [[nodiscard]] bool Valid() const noexcept { return turn && avoid && edge && sample; }
};

} // namespace bof3
