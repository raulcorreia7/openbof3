#pragma once

#include <bof3/walk_step.hpp>

#include <cmath>
#include <cstdint>
#include <initializer_list>

namespace bof3 {

// Leave an unstable cell at the first clear heading. When surrounded, prefer
// the lowest reachable cardinal neighbor, preserving the first tie.
struct CellWalk {
    using Facing = WalkStep::Facing;
    struct Point {
        double x, y;
    };
    struct Step {
        int rise;
        bool active;
    };
    struct Terrain {
        bool (*open)(Facing);
        Point (*neighbor)(Facing);
        Step (*sample)(Point, Facing);
        int (*floor)(Point);
    };
    struct Fall {
        Facing facing;
        std::int64_t height, speed;
    };

    Facing (*choose)(Facing, int, int, Terrain) = [](Facing start, int height, int limit, Terrain terrain) {
        constexpr auto directions = static_cast<unsigned>(Facing::None);
        for (unsigned i = 0; i < directions; ++i) {
            const auto next = static_cast<Facing>((static_cast<unsigned>(start) + i) % directions);
            if (terrain.open(next)) return next;
        }
        auto best = start;
        int lowest = height;
        for (auto facing : {Facing::North, Facing::East, Facing::South, Facing::West}) {
            const auto point = terrain.neighbor(facing);
            const auto step = terrain.sample(point, Facing::North);
            // The rejection probe and the candidate read have separate effects.
            if (step.active && step.rise > limit && height < terrain.floor(point)) continue;
            const auto floor = terrain.floor(point);
            if (floor < lowest) {
                best = facing;
                lowest = floor;
            }
        }
        return best;
    };

    bool (*ledge)(Facing, Point, bool, int, Terrain) = [](Facing facing, Point at, bool wide, int limit,
                                                          Terrain terrain) {
        if (facing != Facing::East && facing != Facing::South) return false;
        const bool east = facing == Facing::East;
        const double along = east ? at.x : at.y;
        const double across = east ? at.y : at.x;
        const bool between_cells = std::floor(along) != along;
        if (between_cells != wide) return false;
        const double edge = along + (wide ? 1.0 : 0.5);
        const auto raised = [&](double offset, Facing direction) {
            const double side = std::floor(across) + offset;
            const auto step = terrain.sample(east ? Point{edge, side} : Point{side, edge}, direction);
            return step.active && step.rise > limit;
        };
        if (!raised(0, facing)) return false;
        const bool aligned = std::floor(across) == across;
        if (!wide && aligned) return true;
        if (!raised(0.5, facing)) return false;
        // The trailing corner also uses the east probe when facing south.
        return !wide || !aligned || raised(-0.5, Facing::East);
    };

    int gravity{8};
    int exit_depth{257};
    Fall (*spin)(Facing, int, int, int) noexcept = [](Facing facing, int height, int velocity, int gravity) noexcept {
        const auto next = (static_cast<unsigned>(facing) + 1) % static_cast<unsigned>(Facing::None);
        const auto speed = std::int64_t{velocity} - gravity;
        return Fall{static_cast<Facing>(next), height + speed, speed};
    };
    [[nodiscard]] bool below_exit(int floor, int height) const noexcept {
        return std::int64_t{floor} - height >= exit_depth;
    }

    [[nodiscard]] bool valid() const noexcept { return choose && ledge && spin; }
};

} // namespace bof3
