#pragma once

#include <bof3/assets/schema/types.hpp>

#include <cmath>
#include <limits>
#include <utility>

namespace bof3 {

// Encounter placement and area collision check reach separation, footprint clearance
// and X-first path traversal against the clearance grid only. They never advance a
// scenario or actor.
struct FieldPath {
    static constexpr u64 kClearanceGradeStride = 4u;
    static constexpr u32 kClearanceVertical = 3u;
    static constexpr u32 kClearanceCorner = 4u;
    static constexpr u32 kClearanceDiagonal = 5u;
    static constexpr u32 kSubCellGradeCount = 4u;
    static constexpr u32 kSubCellBothAllowed = 3u;

    struct Cell {
        i32 x{}, y{};
        bool operator==(const Cell&) const = default;
    };
    struct Point {
        f64 x{}, y{};
        bool operator==(const Point&) const = default;
    };
    struct Footprint {
        u32 reach{};
        u64 minimum_clearance = u64{reach} * kClearanceGradeStride + 1;
    };
    using Clearance = u32 (*)(i32, i32);

    using Step = bool (*)(Cell, Cell, Clearance) noexcept;
    Step step = [](Cell a, Cell b, Clearance clearance) noexcept {
        if (a == b) return true;
        if (a.x > b.x || (a.x == b.x && a.y > b.y)) std::swap(a, b);
        const auto origin = clearance(a.x, a.y);
        const bool horizontal = origin >= 2 && origin != kClearanceVertical;
        if (a.y == b.y) return horizontal;
        if (a.x == b.x) return origin >= kClearanceVertical;
        if (a.y < b.y) return origin >= kClearanceDiagonal;
        const auto opposite = clearance(a.x, b.y);
        return opposite >= kClearanceCorner || (horizontal && opposite >= kClearanceVertical);
    };

    // True when two square footprints of half-extent (reach + 1) * 0.5 cells do not overlap.
    bool (*separated)(Point, Point, u32, u32) noexcept = [](Point from, Point to, u32 reach, u32 other) noexcept {
        const f64 limit = (static_cast<f64>(reach) + static_cast<f64>(other) + 2.0) * 0.5;
        const f64 dx = from.x - to.x;
        const f64 dy = from.y - to.y;
        return std::abs(dx) >= limit || std::abs(dy) >= limit;
    };

    // Each clearance grade identifies the allowed half-cell offsets at the footprint origin.
    bool (*footprint)(Point, Footprint, Clearance) noexcept = [](Point pos, Footprint size,
                                                                 Clearance clearance) noexcept {
        const f64 x = pos.x - size.reach * 0.5;
        const f64 y = pos.y - size.reach * 0.5;
        const auto valid_cell = [](f64 cell) {
            return cell >= std::numeric_limits<i32>::min() &&
                   cell < static_cast<f64>(std::numeric_limits<i32>::max()) + 1;
        };
        if (!clearance || !valid_cell(x) || !valid_cell(y)) return false;
        const auto cell_x = static_cast<i32>(std::floor(x));
        const auto cell_y = static_cast<i32>(std::floor(y));
        const u32 tile = clearance(cell_x, cell_y);
        if (tile < size.minimum_clearance) return false;
        const auto sub = tile - size.minimum_clearance;
        if (sub >= kSubCellGradeCount) return true;
        const bool half_x = x - cell_x >= 0.5;
        const bool half_y = y - cell_y >= 0.5;
        if (half_x && half_y) return false;
        if (half_x) return sub == 1u || sub == kSubCellBothAllowed;
        if (half_y) return sub == 2u || sub == kSubCellBothAllowed;
        return sub == 0u;
    };

    [[nodiscard]] bool Walk(Cell from, Cell to, Clearance clearance) const noexcept {
        return Traverse(from, to, clearance) || Traverse(to, from, clearance);
    }

    [[nodiscard]] bool Valid() const noexcept { return step && separated && footprint; }

private:
    bool Traverse(Cell pos, Cell goal, Clearance clearance) const noexcept {
        while (pos != goal) {
            const Cell before = pos;
            if (pos.x != goal.x) {
                const Cell next{pos.x + (pos.x < goal.x ? 1 : -1), pos.y};
                if (step(pos, next, clearance)) pos = next;
            }
            if (pos.y != goal.y) {
                const Cell next{pos.x, pos.y + (pos.y < goal.y ? 1 : -1)};
                if (step(pos, next, clearance)) pos = next;
            }
            if (pos == before) return false;
        }
        return true;
    }
};

} // namespace bof3
