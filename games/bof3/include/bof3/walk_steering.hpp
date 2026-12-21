#pragma once

#include <bof3/walk_step.hpp>

#include <cstdint>
#include <span>

namespace bof3 {

// A diagonal approach can slide along the unobstructed axis. A cardinal
// approach keeps its heading, even when both neighbouring heights differ.
struct WalkSteering {
    using Facing = WalkStep::Facing;
    struct Point {
        std::int64_t x, y;
    };
    struct Segment {
        Point from, to;
    };
    enum class Axis : std::uint8_t { Horizontal, Vertical };
    struct Edge {
        Segment span;
        Axis axis;
    };
    struct Choice {
        Facing facing;
        bool blocked;
    };

    [[nodiscard]] static constexpr Facing opposite(Facing facing) noexcept {
        constexpr auto headings = static_cast<unsigned>(Facing::None);
        if (facing >= Facing::None) return Facing::None;
        return static_cast<Facing>((static_cast<unsigned>(facing) + headings / 2) % headings);
    }

    [[nodiscard]] static constexpr bool diagonal(Facing facing) noexcept {
        return facing == Facing::NorthEast || facing == Facing::NorthWest || facing == Facing::SouthEast ||
               facing == Facing::SouthWest;
    }

    Facing (*turn)(Facing, Facing, Facing, Facing) noexcept = [](Facing current, Facing first, Facing second,
                                                                 Facing target) noexcept {
        if (!diagonal(current)) return current;
        return current == first || current == second ? target : opposite(target);
    };
    Choice (*avoid)(Facing, Facing, bool, bool) noexcept = [](Facing current, Facing target, bool first,
                                                              bool second) noexcept {
        if (first == second) return Choice{current, first};
        return Choice{first ? target : opposite(target), false};
    };

    // Sample one edge at a time. A height probe can change the next origin or heading.
    Edge (*edge)(Point, Point, Facing, unsigned) noexcept = [](Point actor, Point goal, Facing facing,
                                                               unsigned index) noexcept {
        const auto across = [goal](std::int64_t a, std::int64_t b) {
            return Edge{{{a, goal.y}, {b, goal.y}}, Axis::Horizontal};
        };
        const auto along = [goal](std::int64_t a, std::int64_t b) {
            return Edge{{{goal.x, a}, {goal.x, b}}, Axis::Vertical};
        };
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
    Segment (*sample)(Point, Segment, bool, unsigned) noexcept = [](Point actor, Segment path, bool wide,
                                                                    unsigned index) noexcept {
        if (!index) return path;
        struct Side {
            Axis axis;
            int offset;
        };
        // Each read may shift the origin of the next one.
        using enum Axis;
        constexpr Side narrow_edges[] = {{Vertical, 0}, {Horizontal, 0}, {Vertical, 1}, {Horizontal, 1}};
        constexpr Side wide_edges[] = {{Horizontal, 0}, {Horizontal, 1},  {Vertical, 0},
                                       {Vertical, 1},   {Horizontal, -1}, {Vertical, -1}};
        const auto sides = wide ? std::span<const Side>{wide_edges} : std::span<const Side>{narrow_edges};
        if (index > sides.size()) return path;
        const auto side = sides[index - 1];
        if (side.axis == Vertical) {
            const auto x = actor.x + side.offset;
            return Segment{{x, path.from.y}, {x, path.to.y}};
        }
        const auto y = actor.y + side.offset;
        return Segment{{path.from.x, y}, {path.to.x, y}};
    };
    [[nodiscard]] bool valid() const noexcept { return turn && avoid && edge && sample; }
};

} // namespace bof3
