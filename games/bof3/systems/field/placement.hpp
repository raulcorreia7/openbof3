#pragma once

#include <bof3/assets/schema/types.hpp>

#include <array>

namespace bof3 {

// Map cell and placement tests from the field progress state.
// Every decision receives explicit coordinates, flags and non-owning callbacks;
// callers apply cell-coordinate narrowing and observe the step flag.
struct PlacementRules {
    static constexpr i32 kByteMask = 0xFF;
    static constexpr i32 kCellTypeMask = 0xF0;
    static constexpr i32 kHalfMask = 0xFFFF;
    static constexpr u32 kWholeFixedMask = 0xFFFF0000u;
    static constexpr u32 kFixedOne = 0x10000u;
    static constexpr i32 kFixedShift = 16;
    static constexpr i32 kHalfFraction = 0x8000;
    static constexpr i32 kStepLimit = 0x41;
    static constexpr i32 kProbeLimit = 193;
    static constexpr usize kCornerCount = 4u;
    static constexpr usize kCornerBr = 3u;
    static constexpr u32 kFacingUp = 1;
    static constexpr u32 kFacingRight = 3;
    static constexpr u32 kFacingDownRight = 4;
    static constexpr u32 kFacingDown = 5;
    static constexpr u32 kFacingLeft = 7;
    static constexpr i32 kCodeBlocked = 0x10;
    static constexpr i32 kCodeBlockedAlt = 0x11;
    static constexpr i32 kCodeSplit = 0x20;
    static constexpr i32 kCodeSplitAlt = 0x21;
    static constexpr i32 kCodeAltBlocked = 0xA0;
    static constexpr i32 kCodeAltBlockedVariant = 0xA2;
    static constexpr i32 kCodeThreshold = 0xC0;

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

    [[nodiscard]] static constexpr i32 FixedInt(i32 value) noexcept { return value >> kFixedShift; }

    [[nodiscard]] static constexpr i16 Narrow16(i32 value) noexcept {
        return static_cast<i16>(static_cast<u16>(static_cast<u32>(value)));
    }

    // Whole-cell 16.16 word after the Coord integer assignment truncates to s16.
    [[nodiscard]] static constexpr i32 WholeFixed(i32 value) noexcept {
        return static_cast<i32>(static_cast<u32>(value) & kWholeFixedMask);
    }

    [[nodiscard]] static constexpr i32 OffsetFixed(i32 whole, i32 cells) noexcept {
        return static_cast<i32>(static_cast<u32>(whole) + static_cast<u32>(cells) * kFixedOne);
    }

    [[nodiscard]] static constexpr i32 Fraction(i32 whole, u32 value) noexcept {
        return static_cast<i32>(static_cast<u32>(whole) | value);
    }

    [[nodiscard]] static u8 TestMapCellsDefault(const MapCellsQuery& query, const PlacementRules& rules) noexcept {
        if (!rules.map_cells_narrow || !rules.map_cells_wide) return 0;
        MapCellsQuery state = query;
        state.wanted_code &= kByteMask;
        if (state.flag != 0) return static_cast<u8>(rules.map_cells_wide(state, rules));
        return rules.map_cells_narrow(state, rules);
    }

    // Each group samples every cell before deciding. A callback can observe
    // both the order and the full set of reads, even when the first code fails.
    static bool CellMatches(const MapCellsQuery& query, i32 x, i32 y) noexcept {
        const auto code = query.cell_code(query.context, x, y);
        return (code & (query.mask_cells ? kCellTypeMask : kByteMask)) == (query.wanted_code & kByteMask);
    }

    static std::array<bool, kCornerCount> Corners(const MapCellsQuery& query, i32 x, i32 y) noexcept {
        return {CellMatches(query, x, y), CellMatches(query, x + 1, y), CellMatches(query, x, y + 1),
                CellMatches(query, x + 1, y + 1)};
    }

    [[nodiscard]] static u8 MapCellsNarrowDefault(const MapCellsQuery& query, const PlacementRules&) noexcept {
        if (!query.cell_code) return 0;
        const auto cells = Corners(query, FixedInt(query.pos_x), FixedInt(query.pos_y));
        const bool right = (query.pos_x & kHalfMask) != 0;
        const bool below = (query.pos_y & kHalfMask) != 0;
        return cells[0] && (!right || cells[1]) && (!below || cells[2]) && (!right || !below || cells[kCornerBr]);
    }

    [[nodiscard]] static i32 MapCellsWideDefault(const MapCellsQuery& query, const PlacementRules&) noexcept {
        if (!query.cell_code) return 0;
        const auto x = FixedInt(query.pos_x);
        const auto y = FixedInt(query.pos_y);
        for (const bool match : Corners(query, x, y)) {
            if (!match) return 0;
        }
        const bool left = (query.pos_x & kHalfMask) == 0;
        const bool above = (query.pos_y & kHalfMask) == 0;
        if (left) {
            const bool top = CellMatches(query, x - 1, y);
            const bool bottom = CellMatches(query, x - 1, y + 1);
            if (!top || !bottom) return 0;
        }
        if (above) {
            const bool first = CellMatches(query, x, y - 1);
            const bool second = CellMatches(query, x + 1, y - 1);
            if (!first || !second) return 0;
        }
        return !left || !above || CellMatches(query, x - 1, y - 1);
    }

    [[nodiscard]] static i32 TestPlacementDefault(const PlacementQuery& query, const PlacementRules& rules) noexcept {
        if (!rules.placement_narrow || !rules.placement_wide) return 1;
        const i32 result = (query.probe_flag & kByteMask) == 0 ? rules.placement_narrow(query, rules)
                                                               : rules.placement_wide(query, rules);
        return result & kByteMask;
    }

    [[nodiscard]] static bool PlacementCellsBlockedDefault(const PlacementQuery& query,
                                                           const PlacementRules&) noexcept {
        if (!query.cell_test_corners || !query.field_flags) return true;
        const auto clear = [&query](i32 wanted, u8 mask) noexcept {
            return (query.cell_test_corners(query.context, query.pos_x, query.pos_y, query.probe_flag, wanted, mask) &
                    kByteMask) != 0;
        };
        for (const u8 code : kProbeCodes) {
            if (!clear(code, 1)) return true;
        }
        if (!clear(kCodeBlocked, 0)) return true;
        if ((query.field_flags(query.context) & 1) == 0) {
            if (!clear(kCodeBlockedAlt, 0)) return true;
        }
        if (!clear(kCodeSplit, 0)) {
            if (!clear(kCodeSplitAlt, 0)) return true;
        }
        if (!clear(kCodeThreshold, 0)) {
            if (!clear(kCodeAltBlocked, 1)) return true;
        }
        return !clear(kCodeAltBlockedVariant, 0);
    }

    [[nodiscard]] static bool HeightStepBlocked(const PlacementQuery& query, i32 pos_x, i32 pos_y,
                                                u32 direction) noexcept {
        const HeightStep step = query.height_step(query.context, pos_x, pos_y, direction);
        return Narrow16(step.height) >= kStepLimit && step.active;
    }

    [[nodiscard]] static i32 RangeClear(const PlacementQuery& query, i32 mode) noexcept {
        const i64 height = query.height_read(query.context, query.pos_x, query.pos_y);
        const auto delta = height - query.probe_range;
        if (delta <= -kProbeLimit || delta >= kProbeLimit) return 1;
        const i32 saved = query.actor_height(query.context);
        query.set_actor_height(query.context, query.probe_range);
        const bool found = query.find_actor(query.context, query.pos_x, query.pos_y, mode) != -1;
        query.set_actor_height(query.context, saved);
        return found ? 1 : 0;
    }

    [[nodiscard]] static i32 PlacementNarrowDefault(const PlacementQuery& query, const PlacementRules& rules) noexcept {
        if (!rules.cells_blocked) return 1;
        PlacementQuery blocked = query;
        blocked.probe_flag = 0;
        if (rules.cells_blocked(blocked, rules)) return 1;
        if (!query.height_step || !query.height_read || !query.find_actor || !query.actor_height ||
            !query.set_actor_height)
            return 1;
        if ((query.pos_x & kHalfMask) != 0 && HeightStepBlocked(query, query.pos_x, query.pos_y, kFacingRight))
            return 1;
        if ((query.pos_y & kHalfMask) != 0 && HeightStepBlocked(query, query.pos_x, query.pos_y, kFacingDown)) return 1;
        if ((query.pos_x & kHalfMask) != 0 && (query.pos_y & kHalfMask) != 0 &&
            HeightStepBlocked(query, query.pos_x, query.pos_y, kFacingDownRight))
            return 1;
        return RangeClear(query, 0);
    }

    [[nodiscard]] static bool HasPlacementHooks(const PlacementQuery& query) noexcept {
        return query.height_step && query.height_read && query.find_actor && query.actor_height &&
               query.set_actor_height;
    }

    [[nodiscard]] static bool WideAlignedXBlocked(const PlacementQuery& query, i32 x, i32 y, i32 half_x,
                                                  i32 half_y) noexcept {
        const auto x_left = OffsetFixed(x, -1);
        const auto x_right = OffsetFixed(x, 1);
        const auto y_down = OffsetFixed(y, 1);
        return HeightStepBlocked(query, Fraction(x_left, kHalfFraction), y, kFacingLeft) ||
               HeightStepBlocked(query, Fraction(x_left, kHalfFraction), y_down, kFacingLeft) ||
               HeightStepBlocked(query, half_x, y_down, kFacingLeft) ||
               HeightStepBlocked(query, x_left, half_y, kFacingUp) ||
               HeightStepBlocked(query, x_right, half_y, kFacingUp);
    }

    [[nodiscard]] static bool WideAlignedYBlocked(const PlacementQuery& query, i32 x, i32 y, i32 half_x,
                                                  i32 half_y) noexcept {
        const auto y_up = OffsetFixed(y, -1);
        const auto y_down = OffsetFixed(y, 1);
        const auto x_right = OffsetFixed(x, 1);
        return HeightStepBlocked(query, x, Fraction(y_up, kHalfFraction), kFacingUp) ||
               HeightStepBlocked(query, x_right, Fraction(y_up, kHalfFraction), kFacingUp) ||
               HeightStepBlocked(query, x_right, half_y, kFacingUp) ||
               HeightStepBlocked(query, half_x, y_up, kFacingRight) ||
               HeightStepBlocked(query, half_x, y_down, kFacingRight);
    }

    [[nodiscard]] static bool WideStepsBlocked(const PlacementQuery& query) noexcept {
        const i32 x = WholeFixed(query.pos_x);
        const i32 y = WholeFixed(query.pos_y);
        const bool x_aligned = (query.pos_x & kHalfMask) == 0;
        const bool y_aligned = (query.pos_y & kHalfMask) == 0;
        const auto half_x = Fraction(x, kHalfFraction);
        const auto half_y = Fraction(y, kHalfFraction);
        if (HeightStepBlocked(query, half_x, half_y, kFacingDownRight)) return true;
        if (HeightStepBlocked(query, half_x, y, kFacingRight)) return true;
        if (HeightStepBlocked(query, x, half_y, kFacingDown)) return true;
        if (x_aligned && WideAlignedXBlocked(query, x, y, half_x, half_y)) return true;
        if (y_aligned && WideAlignedYBlocked(query, x, y, half_x, half_y)) return true;
        if (x_aligned && y_aligned) {
            const auto corner_x = Fraction(OffsetFixed(x, -1), kHalfFraction);
            const auto corner_y = Fraction(OffsetFixed(y, -1), kHalfFraction);
            if (HeightStepBlocked(query, corner_x, corner_y, 0)) return true;
        }
        return false;
    }

    [[nodiscard]] static i32 PlacementWideDefault(const PlacementQuery& query, const PlacementRules& rules) noexcept {
        if (!rules.cells_blocked) return 1;
        PlacementQuery blocked = query;
        blocked.probe_flag = 1;
        if (rules.cells_blocked(blocked, rules)) return 1;
        if (!HasPlacementHooks(query) || WideStepsBlocked(query)) return 1;
        return RangeClear(query, 1);
    }

    u8 (*test_map_cells)(const MapCellsQuery&, const PlacementRules&) noexcept = TestMapCellsDefault;
    u8 (*map_cells_narrow)(const MapCellsQuery&, const PlacementRules&) noexcept = MapCellsNarrowDefault;
    i32 (*map_cells_wide)(const MapCellsQuery&, const PlacementRules&) noexcept = MapCellsWideDefault;
    i32 (*test_placement)(const PlacementQuery&, const PlacementRules&) noexcept = TestPlacementDefault;
    bool (*cells_blocked)(const PlacementQuery&, const PlacementRules&) noexcept = PlacementCellsBlockedDefault;
    i32 (*placement_narrow)(const PlacementQuery&, const PlacementRules&) noexcept = PlacementNarrowDefault;
    i32 (*placement_wide)(const PlacementQuery&, const PlacementRules&) noexcept = PlacementWideDefault;

    [[nodiscard]] bool Valid() const noexcept {
        return test_map_cells && map_cells_narrow && map_cells_wide && test_placement && cells_blocked &&
               placement_narrow && placement_wide;
    }
};

} // namespace bof3
