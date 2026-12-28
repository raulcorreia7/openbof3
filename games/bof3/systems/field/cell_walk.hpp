#pragma once

#include <bof3/assets/schema/types.hpp>
#include <bof3/systems/field/walk_step.hpp>

#include <cmath>
#include <initializer_list>

namespace bof3 {

// Leave an unstable cell at the first clear heading. When surrounded, prefer
// the lowest reachable cardinal neighbor, preserving the first tie.
struct CellWalk {
    using Facing = WalkStep::Facing;
    struct Point {
        f64 x, y;
    };
    struct Step {
        i32 rise{};
        bool active{};
    };
    struct Terrain {
        const void* ctx = nullptr;
        bool (*open)(const void* ctx, Facing);
        Point (*neighbor)(const void* ctx, Facing);
        Step (*sample)(const void* ctx, Point, Facing);
        i32 (*floor)(const void* ctx, Point);
    };
    struct Fall {
        Facing facing{};
        i64 height{}, speed{};
    };

    Facing (*choose)(Facing, i32, i32, Terrain) = [](Facing start, i32 height, i32 limit, Terrain terrain) {
        constexpr auto kDirections = static_cast<u32>(Facing::None);
        for (u32 i = 0; i < kDirections; ++i) {
            const auto next = static_cast<Facing>((static_cast<u32>(start) + i) % kDirections);
            if (terrain.open(terrain.ctx, next)) return next;
        }
        auto best = start;
        i32 lowest = height;
        for (auto facing : {Facing::North, Facing::East, Facing::South, Facing::West}) {
            const auto point = terrain.neighbor(terrain.ctx, facing);
            const auto step = terrain.sample(terrain.ctx, point, Facing::North);
            // The rejection probe and the candidate read have separate effects.
            if (step.active && step.rise > limit && height < terrain.floor(terrain.ctx, point)) continue;
            const auto floor = terrain.floor(terrain.ctx, point);
            if (floor < lowest) {
                best = facing;
                lowest = floor;
            }
        }
        return best;
    };

    bool (*ledge)(Facing, Point, bool, i32, Terrain) = [](Facing facing, Point at, bool wide, i32 limit,
                                                          Terrain terrain) {
        if (facing != Facing::East && facing != Facing::South) return false;
        const bool east = facing == Facing::East;
        const f64 along = east ? at.x : at.y;
        const f64 across = east ? at.y : at.x;
        const bool between_cells = std::floor(along) != along;
        if (between_cells != wide) return false;
        const f64 edge = along + (wide ? 1.0 : 0.5);
        const auto raised = [&](f64 offset, Facing direction) {
            const f64 side = std::floor(across) + offset;
            const auto step = terrain.sample(terrain.ctx, east ? Point{edge, side} : Point{side, edge}, direction);
            return step.active && step.rise > limit;
        };
        if (!raised(0, facing)) return false;
        const bool aligned = std::floor(across) == across;
        if (!wide && aligned) return true;
        if (!raised(0.5, facing)) return false;
        // The trailing corner also uses the east probe when facing south.
        return !wide || !aligned || raised(-0.5, Facing::East);
    };

    static constexpr i32 kDefaultGravity = 8;
    static constexpr i32 kDefaultExitDepth = 257;

    i32 gravity{kDefaultGravity};
    i32 exit_depth{kDefaultExitDepth};
    Fall (*spin)(Facing, i32, i32, i32) noexcept = [](Facing facing, i32 height, i32 velocity, i32 gravity) noexcept {
        const auto next = (static_cast<u32>(facing) + 1) % static_cast<u32>(Facing::None);
        const auto speed = i64{velocity} - gravity;
        return Fall{static_cast<Facing>(next), height + speed, speed};
    };
    [[nodiscard]] bool BelowExit(i32 floor, i32 height) const noexcept { return i64{floor} - height >= exit_depth; }

    [[nodiscard]] bool Valid() const noexcept { return choose && ledge && spin; }
};

} // namespace bof3
