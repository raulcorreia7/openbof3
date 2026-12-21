#pragma once

#include <bof3/types.hpp>

#include <array>

namespace bof3 {

// Map cell and placement tests from the field progress state.
// Every decision receives explicit coordinates, flags and non-owning callbacks;
// the transition bridge narrows cell coordinates to the 16-bit provider calls
// and observes the scratchpad step flag.
struct PlacementRules {
    static constexpr i32 kByteMask = 0xFF;
    static constexpr i32 kHalfMask = 0xFFFF;
    static constexpr i32 kHalfFraction = 0x8000;
    static constexpr i32 kStepLimit = 0x41;
    static constexpr i32 kProbeLimit = 193;
    static constexpr u32 kFacingRight = 3;
    static constexpr u32 kFacingDownRight = 4;
    static constexpr u32 kFacingDown = 5;

    static constexpr u8 kProbeCodes[] = {0x30, 0x40, 0x50, 0x80, 0x90, 0xE0, 0xF0};

    struct HeightStep {
        i32 height{};
        bool active{};
    };

    using CellCodeHook = i32 (*)(void* context, i32 cell_x, i32 cell_y);
    using CellTestHook = i32 (*)(void* context, i32 pos_x, i32 pos_y, i32 flag, i32 wanted_code, u8 mask_cells);
    using HeightHook = i32 (*)(void* context, i32 pos_x, i32 pos_y);
    using HeightStepHook = HeightStep (*)(void* context, i32 pos_x, i32 pos_y, u32 direction);
    using FindActorHook = i32 (*)(void* context, i32 pos_x, i32 pos_y, i32 mode);
    using HeightAccessHook = i32 (*)(void* context);
    using SetHeightHook = void (*)(void* context, i32 height);
    using FieldFlagHook = i32 (*)(void* context);

    struct MapCellsQuery {
        i32 pos_x{}, pos_y{};
        i32 flag{};
        i32 wanted_code{};
        u8 mask_cells{};
        void* context{};
        CellCodeHook cell_code{};
    };

    struct PlacementQuery {
        i32 pos_x{}, pos_y{};
        i32 probe_flag{};
        i32 probe_range{};
        void* context{};
        CellTestHook cell_test_corners{};
        HeightHook height_read{};
        HeightStepHook height_step{};
        FindActorHook find_actor{};
        HeightAccessHook actor_height{};
        SetHeightHook set_actor_height{};
        FieldFlagHook field_flags{};
    };

    [[nodiscard]] static constexpr i32 fixed_int(i32 value) noexcept { return value >> 16; }

    [[nodiscard]] static constexpr i16 narrow16(i32 value) noexcept {
        return static_cast<i16>(static_cast<u16>(static_cast<u32>(value)));
    }

    // Whole-cell 16.16 word after the Coord integer assignment truncates to s16.
    [[nodiscard]] static constexpr i32 whole_fixed(i32 value) noexcept {
        return static_cast<i32>(static_cast<u32>(value) & 0xFFFF0000u);
    }

    [[nodiscard]] static constexpr i32 offset_fixed(i32 whole, i32 cells) noexcept {
        return static_cast<i32>(static_cast<u32>(whole) + static_cast<u32>(cells) * 0x10000u);
    }

    [[nodiscard]] static constexpr i32 fraction(i32 whole, u32 value) noexcept {
        return static_cast<i32>(static_cast<u32>(whole) | value);
    }

    [[nodiscard]] static u8 test_map_cells_default(const MapCellsQuery& query, const PlacementRules& rules) noexcept {
        if (!rules.map_cells_narrow || !rules.map_cells_wide) return 0;
        MapCellsQuery state = query;
        state.wanted_code &= kByteMask;
        if (state.flag != 0) return static_cast<u8>(rules.map_cells_wide(state, rules));
        return rules.map_cells_narrow(state, rules);
    }

    // Each group samples every cell before deciding. A callback can observe
    // both the order and the full set of reads, even when the first code fails.
    static bool cell_matches(const MapCellsQuery& query, i32 x, i32 y) noexcept {
        const auto code = query.cell_code(query.context, x, y);
        return (code & (query.mask_cells ? 0xF0 : kByteMask)) == (query.wanted_code & kByteMask);
    }

    static std::array<bool, 4> corners(const MapCellsQuery& query, i32 x, i32 y) noexcept {
        return {cell_matches(query, x, y), cell_matches(query, x + 1, y), cell_matches(query, x, y + 1),
                cell_matches(query, x + 1, y + 1)};
    }

    [[nodiscard]] static u8 map_cells_narrow_default(const MapCellsQuery& query, const PlacementRules&) noexcept {
        if (!query.cell_code) return 0;
        const auto cells = corners(query, fixed_int(query.pos_x), fixed_int(query.pos_y));
        const bool right = (query.pos_x & kHalfMask) != 0;
        const bool below = (query.pos_y & kHalfMask) != 0;
        return cells[0] && (!right || cells[1]) && (!below || cells[2]) && (!right || !below || cells[3]);
    }

    [[nodiscard]] static i32 map_cells_wide_default(const MapCellsQuery& query, const PlacementRules&) noexcept {
        if (!query.cell_code) return 0;
        const auto x = fixed_int(query.pos_x);
        const auto y = fixed_int(query.pos_y);
        for (const bool match : corners(query, x, y)) {
            if (!match) return 0;
        }
        const bool left = (query.pos_x & kHalfMask) == 0;
        const bool above = (query.pos_y & kHalfMask) == 0;
        if (left) {
            const bool top = cell_matches(query, x - 1, y);
            const bool bottom = cell_matches(query, x - 1, y + 1);
            if (!top || !bottom) return 0;
        }
        if (above) {
            const bool first = cell_matches(query, x, y - 1);
            const bool second = cell_matches(query, x + 1, y - 1);
            if (!first || !second) return 0;
        }
        return !left || !above || cell_matches(query, x - 1, y - 1);
    }

    [[nodiscard]] static i32 test_placement_default(const PlacementQuery& query, const PlacementRules& rules) noexcept {
        if (!rules.placement_narrow || !rules.placement_wide) return 1;
        const i32 result = (query.probe_flag & kByteMask) == 0 ? rules.placement_narrow(query, rules)
                                                               : rules.placement_wide(query, rules);
        return result & kByteMask;
    }

    [[nodiscard]] static bool placement_cells_blocked_default(const PlacementQuery& query,
                                                              const PlacementRules&) noexcept {
        if (!query.cell_test_corners || !query.field_flags) return true;
        const auto clear = [&query](i32 wanted, u8 mask) noexcept {
            return (query.cell_test_corners(query.context, query.pos_x, query.pos_y, query.probe_flag, wanted, mask) &
                    kByteMask) != 0;
        };
        for (const u8 code : kProbeCodes) {
            if (!clear(code, 1)) return true;
        }
        if (!clear(0x10, 0)) return true;
        if ((query.field_flags(query.context) & 1) == 0) {
            if (!clear(0x11, 0)) return true;
        }
        if (!clear(0x20, 0)) {
            if (!clear(0x21, 0)) return true;
        }
        if (!clear(0xC0, 0)) {
            if (!clear(0xA0, 1)) return true;
        }
        return !clear(0xA2, 0);
    }

    [[nodiscard]] static bool height_step_blocked(const PlacementQuery& query, i32 pos_x, i32 pos_y,
                                                  u32 direction) noexcept {
        const HeightStep step = query.height_step(query.context, pos_x, pos_y, direction);
        return narrow16(step.height) >= kStepLimit && step.active;
    }

    [[nodiscard]] static i32 range_clear(const PlacementQuery& query, i32 mode) noexcept {
        const i64 height = query.height_read(query.context, query.pos_x, query.pos_y);
        const auto delta = height - query.probe_range;
        if (delta <= -kProbeLimit || delta >= kProbeLimit) return 1;
        const i32 saved = query.actor_height(query.context);
        query.set_actor_height(query.context, query.probe_range);
        const bool found = query.find_actor(query.context, query.pos_x, query.pos_y, mode) != -1;
        query.set_actor_height(query.context, saved);
        return found ? 1 : 0;
    }

    [[nodiscard]] static i32 placement_narrow_default(const PlacementQuery& query,
                                                      const PlacementRules& rules) noexcept {
        if (!rules.cells_blocked) return 1;
        PlacementQuery blocked = query;
        blocked.probe_flag = 0;
        if (rules.cells_blocked(blocked, rules)) return 1;
        if (!query.height_step || !query.height_read || !query.find_actor || !query.actor_height ||
            !query.set_actor_height)
            return 1;
        if ((query.pos_x & kHalfMask) != 0 && height_step_blocked(query, query.pos_x, query.pos_y, kFacingRight))
            return 1;
        if ((query.pos_y & kHalfMask) != 0 && height_step_blocked(query, query.pos_x, query.pos_y, kFacingDown))
            return 1;
        if ((query.pos_x & kHalfMask) != 0 && (query.pos_y & kHalfMask) != 0 &&
            height_step_blocked(query, query.pos_x, query.pos_y, kFacingDownRight))
            return 1;
        return range_clear(query, 0);
    }

    [[nodiscard]] static i32 placement_wide_default(const PlacementQuery& query, const PlacementRules& rules) noexcept {
        if (!rules.cells_blocked) return 1;
        PlacementQuery blocked = query;
        blocked.probe_flag = 1;
        if (rules.cells_blocked(blocked, rules)) return 1;
        if (!query.height_step || !query.height_read || !query.find_actor || !query.actor_height ||
            !query.set_actor_height)
            return 1;

        const i32 x = whole_fixed(query.pos_x);
        const i32 y = whole_fixed(query.pos_y);
        const bool x_aligned = (query.pos_x & kHalfMask) == 0;
        const bool y_aligned = (query.pos_y & kHalfMask) == 0;
        const auto half_x = fraction(x, kHalfFraction);
        const auto half_y = fraction(y, kHalfFraction);
        if (height_step_blocked(query, half_x, half_y, 4)) return 1;
        if (height_step_blocked(query, half_x, y, 3)) return 1;
        if (height_step_blocked(query, x, half_y, 5)) return 1;
        if (x_aligned) {
            const auto x_left = offset_fixed(x, -1);
            const auto x_right = offset_fixed(x, 1);
            const auto y_down = offset_fixed(y, 1);
            if (height_step_blocked(query, fraction(x_left, kHalfFraction), y, 7)) return 1;
            if (height_step_blocked(query, fraction(x_left, kHalfFraction), y_down, 7)) return 1;
            if (height_step_blocked(query, half_x, y_down, 7)) return 1;
            if (height_step_blocked(query, x_left, half_y, 1)) return 1;
            if (height_step_blocked(query, x_right, half_y, 1)) return 1;
        }
        if (y_aligned) {
            const auto y_up = offset_fixed(y, -1);
            const auto y_down = offset_fixed(y, 1);
            const auto x_right = offset_fixed(x, 1);
            if (height_step_blocked(query, x, fraction(y_up, kHalfFraction), 1)) return 1;
            if (height_step_blocked(query, x_right, fraction(y_up, kHalfFraction), 1)) return 1;
            if (height_step_blocked(query, x_right, half_y, 1)) return 1;
            if (height_step_blocked(query, half_x, y_up, 3)) return 1;
            if (height_step_blocked(query, half_x, y_down, 3)) return 1;
        }
        if (x_aligned && y_aligned) {
            const auto corner_x = fraction(offset_fixed(x, -1), kHalfFraction);
            const auto corner_y = fraction(offset_fixed(y, -1), kHalfFraction);
            if (height_step_blocked(query, corner_x, corner_y, 0)) return 1;
        }
        return range_clear(query, 1);
    }

    u8 (*test_map_cells)(const MapCellsQuery&, const PlacementRules&) noexcept = test_map_cells_default;
    u8 (*map_cells_narrow)(const MapCellsQuery&, const PlacementRules&) noexcept = map_cells_narrow_default;
    i32 (*map_cells_wide)(const MapCellsQuery&, const PlacementRules&) noexcept = map_cells_wide_default;
    i32 (*test_placement)(const PlacementQuery&, const PlacementRules&) noexcept = test_placement_default;
    bool (*cells_blocked)(const PlacementQuery&, const PlacementRules&) noexcept = placement_cells_blocked_default;
    i32 (*placement_narrow)(const PlacementQuery&, const PlacementRules&) noexcept = placement_narrow_default;
    i32 (*placement_wide)(const PlacementQuery&, const PlacementRules&) noexcept = placement_wide_default;

    [[nodiscard]] bool valid() const noexcept {
        return test_map_cells && map_cells_narrow && map_cells_wide && test_placement && cells_blocked &&
               placement_narrow && placement_wide;
    }
};

} // namespace bof3
