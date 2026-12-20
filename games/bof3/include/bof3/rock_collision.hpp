#pragma once

#include <cstdint>

namespace bof3 {

// Pushed rock collision probes, hit responses and projectile hit tests.
// Every rule and hook receives its inputs and non-owning context explicitly;
// the transition bridge gathers the retail actor and area records and forwards
// the original hooks in call order.
struct RockCollision {
    static constexpr std::uint8_t kFacingUp = 1;
    static constexpr std::uint8_t kFacingRight = 3;
    static constexpr std::uint8_t kFacingDown = 5;
    static constexpr std::uint8_t kFacingLeft = 7;

    using GridHook = int (*)(void* context, int cell_x, int cell_y);
    using HeightSampleHook = int (*)(void* context, int x, int y);
    using CellCodeHook = int (*)(void* context, int cell_x, int cell_y);
    using HeightProbeHook = int (*)(void* context, int x, int y, unsigned direction);
    using FindActorHook = int (*)(void* context, int x, int y, int reach);
    using SignalSlotHook = void (*)(void* context, int slot);
    using SignalHook = void (*)(void* context);

    struct CellQuery {
        std::int32_t raw_x{}, raw_y{};
        std::int32_t actor_z{};
        void* context{};
        GridHook grid{};
        HeightSampleHook height_sample{};
        CellCodeHook cell_code{};
    };

    struct PointQuery {
        std::int32_t x{}, y{};
        std::int32_t actor_z{};
        std::int32_t velocity_x{}, velocity_y{};
        std::uint8_t direction{};
        void* context{};
        HeightProbeHook height_probe{};
        GridHook grid{};
        HeightSampleHook height_sample{};
        CellCodeHook cell_code{};
    };

    struct AheadQuery {
        PointQuery point{};
        std::int32_t step_x{}, step_y{};
    };

    struct HitQuery {
        std::int32_t x{}, y{};
        void* context{};
        FindActorHook find_actor{};
        SignalSlotHook signal_actor{};
        FindActorHook find_party{};
        SignalSlotHook signal_party{};
        SignalHook set_mode_end{};
        SignalHook anim_step_loop{};
        SignalHook set_draw_mode{};
    };

    struct ProjectileQuery {
        std::int32_t x{}, y{};
        std::int32_t leader_z{};
        void* context{};
        FindActorHook find_actor{};
        SignalSlotHook signal_actor{};
        HeightSampleHook height_sample{};
        CellCodeHook cell_code{};
    };

    [[nodiscard]] static constexpr std::int16_t narrow16(std::int32_t value) noexcept {
        return static_cast<std::int16_t>(static_cast<std::uint16_t>(static_cast<std::uint32_t>(value)));
    }

    [[nodiscard]] static constexpr std::int32_t wrap_add(std::int32_t left, std::int32_t right) noexcept {
        return static_cast<std::int32_t>(static_cast<std::uint32_t>(left) + static_cast<std::uint32_t>(right));
    }

    [[nodiscard]] static constexpr std::int32_t whole_coord(std::int16_t cell) noexcept {
        return static_cast<std::int32_t>(static_cast<std::uint32_t>(static_cast<std::uint16_t>(cell)) << 16);
    }

    [[nodiscard]] static constexpr std::int32_t half_coord(std::int32_t whole) noexcept {
        return static_cast<std::int32_t>((static_cast<std::uint32_t>(whole) << 16) | 0x8000u);
    }

    // A solid map cell, a cliff height above the rock or a drop below it.
    // Grid first; only a present cell samples height and cell code in that order.
    [[nodiscard]] static bool cell_blocked_default(void*, const CellQuery& query) noexcept {
        if (!query.grid) return false;
        const std::int16_t x = narrow16(query.raw_x);
        const std::int16_t y = narrow16(query.raw_y);

        if (query.grid(query.context, x, y) == 0) return true;
        if (!query.height_sample || !query.cell_code) return false;
        const std::int32_t origin = whole_coord(x);
        const std::int32_t tile_y = whole_coord(y);
        const auto dist = query.height_sample(query.context, origin, tile_y);
        const std::int32_t tile = query.cell_code(query.context, x, y);
        const auto elevation = query.actor_z;
        if (static_cast<std::int64_t>(elevation) - dist < 257 && (tile & 0xF0) == 0xF0) {
            return true;
        }
        if (elevation == dist) {
            return (tile & 0xFF) == 0x10 || (tile & 0xF0) == 0x20 || (tile & 0xF0) == 0xA0;
        }
        return elevation < dist;
    }

    // Own cell, leading half cell and the next cell along the rock velocity.
    [[nodiscard]] static bool point_blocked_default(void* context, const PointQuery& query,
                                                    const RockCollision& rules) noexcept {
        if (!rules.cell_blocked) return false;
        const std::int32_t x = query.x;
        const std::int32_t y = query.y;
        const std::int32_t xh = x >> 16;
        const std::int32_t yh = y >> 16;

        const auto cell = [&](std::int32_t cell_x, std::int32_t cell_y) noexcept {
            return CellQuery{cell_x,         cell_y, query.actor_z, query.context, query.grid, query.height_sample,
                             query.cell_code};
        };
        if (rules.cell_blocked(context, cell(xh, yh))) return true;

        std::int32_t next_x;
        std::int32_t next_y;
        if (query.velocity_x != 0) {
            if ((static_cast<std::uint32_t>(x) & 0xFFFFu) == 0u) return false;
            if (!query.height_probe || !query.height_sample) return false;
            const std::int32_t probe = half_coord(xh);
            if (query.height_probe(query.context, probe, y, query.direction) != 0) {
                if (query.actor_z < query.height_sample(query.context, probe, y)) return true;
            }
            if (query.velocity_x <= 0) return false;
            next_x = narrow16(xh + 1);
            next_y = yh;
        } else {
            if ((static_cast<std::uint32_t>(y) & 0xFFFFu) == 0u) return false;
            if (!query.height_probe || !query.height_sample) return false;
            const std::int32_t probe = half_coord(yh);
            if (query.height_probe(query.context, x, probe, query.direction) != 0) {
                if (query.actor_z < query.height_sample(query.context, x, probe)) return true;
            }
            if (query.velocity_y <= 0) return false;
            next_x = xh;
            next_y = narrow16(yh + 1);
        }
        return rules.cell_blocked(context, cell(next_x, next_y));
    }

    // Two facing steps ahead, with the step offsets supplied by the world.
    [[nodiscard]] static bool blocked_ahead_default(void* context, const AheadQuery& query,
                                                    const RockCollision& rules) noexcept {
        if (!rules.point_blocked) return false;
        PointQuery moved = query.point;
        moved.x = wrap_add(moved.x, static_cast<std::int32_t>(static_cast<std::uint32_t>(query.step_x) * 2u));
        moved.y = wrap_add(moved.y, static_cast<std::int32_t>(static_cast<std::uint32_t>(query.step_y) * 2u));
        return rules.point_blocked(context, moved, rules);
    }

    // The leading cell edge selected by the facing. Only the four cardinal
    // directions move the probe; diagonals keep the rock's own position.
    [[nodiscard]] static bool blocked_at_edge_default(void* context, const PointQuery& query,
                                                      const RockCollision& rules) noexcept {
        if (!rules.point_blocked) return false;
        PointQuery moved = query;
        switch (query.direction) {
        case kFacingUp:
            if ((static_cast<std::uint32_t>(moved.y) & 0x8000u) == 0u) moved.y = wrap_add(moved.y, -0x10000);
            break;
        case kFacingRight:
            if ((static_cast<std::uint32_t>(moved.x) & 0x8000u) != 0u) moved.x = wrap_add(moved.x, 0x10000);
            break;
        case kFacingDown:
            if ((static_cast<std::uint32_t>(moved.y) & 0x8000u) != 0u) moved.y = wrap_add(moved.y, 0x10000);
            break;
        case kFacingLeft:
            if ((static_cast<std::uint32_t>(moved.x) & 0x8000u) == 0u) moved.x = wrap_add(moved.x, -0x10000);
            break;
        default:
            break;
        }
        return rules.point_blocked(context, moved, rules);
    }

    // A rock touched by an actor or party member ends and flags that target.
    // The party lookup runs only when no actor was found, and -1 ends without
    // the mode/animation/draw callbacks. IDs retain the width of the lookup result.
    [[nodiscard]] static bool rock_hit_default(void*, const HitQuery& query) noexcept {
        if (!query.find_actor || !query.signal_actor || !query.find_party || !query.signal_party ||
            !query.set_mode_end || !query.anim_step_loop || !query.set_draw_mode)
            return false;
        const int slot = query.find_actor(query.context, query.x, query.y, 0);
        if (slot >= 0) {
            query.signal_actor(query.context, slot);
        } else {
            const int other = query.find_party(query.context, query.x, query.y, 0);
            if (other < 0) return false;
            if (other != 0) query.signal_party(query.context, other);
        }
        query.set_mode_end(query.context);
        query.anim_step_loop(query.context);
        query.set_draw_mode(query.context);
        return true;
    }

    // A projectile hit: an actor in range, or high ground/blocked cell beyond
    // the leader's height. The height sample gates the cell-code read.
    [[nodiscard]] static bool projectile_hit_default(void*, const ProjectileQuery& query) noexcept {
        if (!query.find_actor || !query.signal_actor || !query.height_sample || !query.cell_code) return false;
        const int id = query.find_actor(query.context, query.x, query.y, 0);
        if (id >= 0) {
            query.signal_actor(query.context, id);
            return true;
        }
        if (static_cast<std::int64_t>(query.leader_z) + 64 < query.height_sample(query.context, query.x, query.y)) {
            return true;
        }
        const std::int16_t cell_x = narrow16(query.x >> 16);
        const std::int16_t cell_y = narrow16(query.y >> 16);
        return (query.cell_code(query.context, cell_x, cell_y) & 0xFF) == 0x11;
    }

    // Explicit non-owning context for replaceable policy rules.
    void* context{};
    bool (*cell_blocked)(void* context, const CellQuery&) noexcept = cell_blocked_default;
    bool (*point_blocked)(void* context, const PointQuery&, const RockCollision&) noexcept = point_blocked_default;
    bool (*blocked_ahead)(void* context, const AheadQuery&, const RockCollision&) noexcept = blocked_ahead_default;
    bool (*blocked_at_edge)(void* context, const PointQuery&, const RockCollision&) noexcept = blocked_at_edge_default;
    bool (*rock_hit)(void* context, const HitQuery&) noexcept = rock_hit_default;
    bool (*projectile_hit)(void* context, const ProjectileQuery&) noexcept = projectile_hit_default;

    [[nodiscard]] bool valid() const noexcept {
        return cell_blocked && point_blocked && blocked_ahead && blocked_at_edge && rock_hit && projectile_hit;
    }
};

} // namespace bof3
