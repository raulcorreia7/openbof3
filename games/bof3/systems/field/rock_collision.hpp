#pragma once

#include <bof3/assets/schema/types.hpp>

namespace bof3 {

// Pushed rock collision probes, hit responses and projectile hit tests.
// Every rule and hook receives its inputs and non-owning context explicitly;
// callers gather the actor and area records and invoke hooks in call order.
struct RockCollision {
    static constexpr u8 kFacingUp = 1;
    static constexpr u8 kFacingRight = 3;
    static constexpr u8 kFacingDown = 5;
    static constexpr u8 kFacingLeft = 7;
    static constexpr i32 kFixedShift = 16;
    static constexpr i32 kFixedOne = 0x10000;
    static constexpr u32 kHalfFixed = 0x8000u;
    static constexpr u32 kFractionMask = 0xFFFFu;
    static constexpr i32 kByteMask = 0xFF;
    static constexpr i32 kCellTypeMask = 0xF0;
    static constexpr i32 kCellCodeWall = 0xF0;
    static constexpr i32 kCellCodeBlockedExact = 0x10;
    static constexpr i32 kCellCodeProjectileWall = 0x11;
    static constexpr i32 kCellCodeSplitLayer = 0x20;
    static constexpr i32 kCellCodeAltBlocked = 0xA0;
    static constexpr i64 kWallCeilingClearance = 257;
    static constexpr i64 kProjectileHeightMargin = 64;

    using GridHook = i32 (*)(void* context, i32 cell_x, i32 cell_y);
    using HeightSampleHook = i32 (*)(void* context, i32 x, i32 y);
    using CellCodeHook = i32 (*)(void* context, i32 cell_x, i32 cell_y);
    using HeightProbeHook = i32 (*)(void* context, i32 x, i32 y, u32 direction);
    using FindActorHook = i32 (*)(void* context, i32 x, i32 y, i32 reach);
    using SignalSlotHook = void (*)(void* context, i32 slot);
    using SignalHook = void (*)(void* context);

    struct CellQuery {
        i32 raw_x{}, raw_y{};
        i32 actor_z{};
        void* context{};
        GridHook grid{};
        HeightSampleHook height_sample{};
        CellCodeHook cell_code{};
    };

    struct PointQuery {
        i32 x{}, y{};
        i32 actor_z{};
        i32 velocity_x{}, velocity_y{};
        u8 direction{};
        void* context{};
        HeightProbeHook height_probe{};
        GridHook grid{};
        HeightSampleHook height_sample{};
        CellCodeHook cell_code{};
    };

    struct AheadQuery {
        PointQuery point{};
        i32 step_x{}, step_y{};
    };

    struct HitQuery {
        i32 x{}, y{};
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
        i32 x{}, y{};
        i32 leader_z{};
        void* context{};
        FindActorHook find_actor{};
        SignalSlotHook signal_actor{};
        HeightSampleHook height_sample{};
        CellCodeHook cell_code{};
    };

    [[nodiscard]] static constexpr i16 Narrow16(i32 value) noexcept {
        return static_cast<i16>(static_cast<u16>(static_cast<u32>(value)));
    }

    [[nodiscard]] static constexpr i32 WrapAdd(i32 left, i32 right) noexcept {
        return static_cast<i32>(static_cast<u32>(left) + static_cast<u32>(right));
    }

    [[nodiscard]] static constexpr i32 WholeCoord(i16 cell) noexcept {
        return static_cast<i32>(static_cast<u32>(static_cast<u16>(cell)) << kFixedShift);
    }

    [[nodiscard]] static constexpr i32 HalfCoord(i32 whole) noexcept {
        return static_cast<i32>((static_cast<u32>(whole) << kFixedShift) | kHalfFixed);
    }

    // A solid map cell, a cliff height above the rock or a drop below it.
    // Grid first; only a present cell samples height and cell code in that order.
    [[nodiscard]] static bool CellBlockedDefault(void*, const CellQuery& query) noexcept {
        if (!query.grid) return false;
        const i16 x = Narrow16(query.raw_x);
        const i16 y = Narrow16(query.raw_y);

        if (query.grid(query.context, x, y) == 0) return true;
        if (!query.height_sample || !query.cell_code) return false;
        const i32 origin = WholeCoord(x);
        const i32 tile_y = WholeCoord(y);
        const auto dist = query.height_sample(query.context, origin, tile_y);
        const i32 tile = query.cell_code(query.context, x, y);
        const auto elevation = query.actor_z;
        if (static_cast<i64>(elevation) - dist < kWallCeilingClearance && (tile & kCellTypeMask) == kCellCodeWall) {
            return true;
        }
        if (elevation == dist) {
            return (tile & kByteMask) == kCellCodeBlockedExact || (tile & kCellTypeMask) == kCellCodeSplitLayer ||
                   (tile & kCellTypeMask) == kCellCodeAltBlocked;
        }
        return elevation < dist;
    }

    [[nodiscard]] static bool HalfCellBlocked(const PointQuery& query, i32 probe_x, i32 probe_y) noexcept {
        return query.height_probe(query.context, probe_x, probe_y, query.direction) != 0 &&
               query.actor_z < query.height_sample(query.context, probe_x, probe_y);
    }

    [[nodiscard]] static bool AxisStepBlocked(void* context, const PointQuery& query, const RockCollision& rules,
                                              bool horizontal) noexcept {
        const i32 xh = query.x >> kFixedShift;
        const i32 yh = query.y >> kFixedShift;
        const i32 coord = horizontal ? query.x : query.y;
        const i32 velocity = horizontal ? query.velocity_x : query.velocity_y;
        if ((static_cast<u32>(coord) & kFractionMask) == 0u || !query.height_probe || !query.height_sample) {
            return false;
        }
        const i32 probe_x = horizontal ? HalfCoord(xh) : query.x;
        const i32 probe_y = horizontal ? query.y : HalfCoord(yh);
        if (HalfCellBlocked(query, probe_x, probe_y)) return true;
        if (velocity <= 0) return false;
        const i32 next_x = horizontal ? Narrow16(xh + 1) : xh;
        const i32 next_y = horizontal ? yh : Narrow16(yh + 1);
        const CellQuery next{next_x,         next_y, query.actor_z, query.context, query.grid, query.height_sample,
                             query.cell_code};
        return rules.cell_blocked(context, next);
    }

    // Own cell, leading half cell and the next cell along the rock velocity.
    [[nodiscard]] static bool PointBlockedDefault(void* context, const PointQuery& query,
                                                  const RockCollision& rules) noexcept {
        if (!rules.cell_blocked) return false;
        const CellQuery own{query.x >> kFixedShift, query.y >> kFixedShift, query.actor_z, query.context, query.grid,
                            query.height_sample,    query.cell_code};
        if (rules.cell_blocked(context, own)) return true;
        return AxisStepBlocked(context, query, rules, query.velocity_x != 0);
    }

    // Two facing steps ahead, with the step offsets supplied by the world.
    [[nodiscard]] static bool BlockedAheadDefault(void* context, const AheadQuery& query,
                                                  const RockCollision& rules) noexcept {
        if (!rules.point_blocked) return false;
        PointQuery moved = query.point;
        moved.x = WrapAdd(moved.x, static_cast<i32>(static_cast<u32>(query.step_x) * 2u));
        moved.y = WrapAdd(moved.y, static_cast<i32>(static_cast<u32>(query.step_y) * 2u));
        return rules.point_blocked(context, moved, rules);
    }

    // The leading cell edge selected by the facing. Only the four cardinal
    // directions move the probe; diagonals keep the rock's own position.
    [[nodiscard]] static bool BlockedAtEdgeDefault(void* context, const PointQuery& query,
                                                   const RockCollision& rules) noexcept {
        if (!rules.point_blocked) return false;
        PointQuery moved = query;
        switch (query.direction) {
        case kFacingUp:
            if ((static_cast<u32>(moved.y) & kHalfFixed) == 0u) moved.y = WrapAdd(moved.y, -kFixedOne);
            break;
        case kFacingRight:
            if ((static_cast<u32>(moved.x) & kHalfFixed) != 0u) moved.x = WrapAdd(moved.x, kFixedOne);
            break;
        case kFacingDown:
            if ((static_cast<u32>(moved.y) & kHalfFixed) != 0u) moved.y = WrapAdd(moved.y, kFixedOne);
            break;
        case kFacingLeft:
            if ((static_cast<u32>(moved.x) & kHalfFixed) == 0u) moved.x = WrapAdd(moved.x, -kFixedOne);
            break;
        default:
            break;
        }
        return rules.point_blocked(context, moved, rules);
    }

    // A rock touched by an actor or party member ends and flags that target.
    // The party lookup runs only when no actor was found, and -1 ends without
    // the mode/animation/draw callbacks. IDs retain the width of the lookup result.
    [[nodiscard]] static bool RockHitDefault(void*, const HitQuery& query) noexcept {
        if (!query.find_actor || !query.signal_actor || !query.find_party || !query.signal_party ||
            !query.set_mode_end || !query.anim_step_loop || !query.set_draw_mode)
            return false;
        const i32 slot = query.find_actor(query.context, query.x, query.y, 0);
        if (slot >= 0) {
            query.signal_actor(query.context, slot);
        } else {
            const i32 other = query.find_party(query.context, query.x, query.y, 0);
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
    [[nodiscard]] static bool ProjectileHitDefault(void*, const ProjectileQuery& query) noexcept {
        if (!query.find_actor || !query.signal_actor || !query.height_sample || !query.cell_code) return false;
        const i32 id = query.find_actor(query.context, query.x, query.y, 0);
        if (id >= 0) {
            query.signal_actor(query.context, id);
            return true;
        }
        if (static_cast<i64>(query.leader_z) + kProjectileHeightMargin <
            query.height_sample(query.context, query.x, query.y)) {
            return true;
        }
        const i16 cell_x = Narrow16(query.x >> kFixedShift);
        const i16 cell_y = Narrow16(query.y >> kFixedShift);
        return (query.cell_code(query.context, cell_x, cell_y) & kByteMask) == kCellCodeProjectileWall;
    }

    // Explicit non-owning context for replaceable policy rules.
    void* context{};
    bool (*cell_blocked)(void* context, const CellQuery&) noexcept = CellBlockedDefault;
    bool (*point_blocked)(void* context, const PointQuery&, const RockCollision&) noexcept = PointBlockedDefault;
    bool (*blocked_ahead)(void* context, const AheadQuery&, const RockCollision&) noexcept = BlockedAheadDefault;
    bool (*blocked_at_edge)(void* context, const PointQuery&, const RockCollision&) noexcept = BlockedAtEdgeDefault;
    bool (*rock_hit)(void* context, const HitQuery&) noexcept = RockHitDefault;
    bool (*projectile_hit)(void* context, const ProjectileQuery&) noexcept = ProjectileHitDefault;

    [[nodiscard]] bool Valid() const noexcept {
        return cell_blocked && point_blocked && blocked_ahead && blocked_at_edge && rock_hit && projectile_hit;
    }
};

} // namespace bof3
