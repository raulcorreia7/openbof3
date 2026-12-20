#pragma once

#include <cmath>
#include <cstdint>
#include <limits>
#include <utility>

namespace bof3 {

// Encounter placement and area collision check reach separation, footprint clearance
// and X-first path traversal against the clearance grid only. They never advance a
// scenario or actor.
struct FieldPath {
    struct Cell {
        int x{}, y{};
        bool operator==(const Cell&) const = default;
    };
    struct Point {
        double x{}, y{};
        bool operator==(const Point&) const = default;
    };
    struct Footprint {
        unsigned reach{};
        std::uint64_t minimum_clearance = std::uint64_t{reach} * 4 + 1;
    };
    using Clearance = unsigned (*)(int, int);

    using Step = bool (*)(Cell, Cell, Clearance) noexcept;
    Step step = [](Cell a, Cell b, Clearance clearance) noexcept {
        if (a == b) return true;
        if (a.x > b.x || (a.x == b.x && a.y > b.y)) std::swap(a, b);
        const auto origin = clearance(a.x, a.y);
        const bool horizontal = origin >= 2 && origin != 3;
        if (a.y == b.y) return horizontal;
        if (a.x == b.x) return origin >= 3;
        if (a.y < b.y) return origin >= 5;
        const auto opposite = clearance(a.x, b.y);
        return opposite >= 4 || (horizontal && opposite >= 3);
    };

    // True when two square footprints of half-extent (reach + 1) * 0.5 cells do not overlap.
    bool (*separated)(Point, Point, unsigned, unsigned) noexcept = [](Point from, Point to, unsigned reach,
                                                                      unsigned other) noexcept {
        const double limit = (static_cast<double>(reach) + static_cast<double>(other) + 2.0) * 0.5;
        const double dx = from.x - to.x;
        const double dy = from.y - to.y;
        return std::abs(dx) >= limit || std::abs(dy) >= limit;
    };

    // Each clearance grade identifies the allowed half-cell offsets at the footprint origin.
    bool (*footprint)(Point, Footprint, Clearance) noexcept = [](Point pos, Footprint size,
                                                                 Clearance clearance) noexcept {
        const double x = pos.x - size.reach * 0.5;
        const double y = pos.y - size.reach * 0.5;
        const auto valid_cell = [](double cell) {
            return cell >= std::numeric_limits<int>::min() &&
                   cell < static_cast<double>(std::numeric_limits<int>::max()) + 1;
        };
        if (!clearance || !valid_cell(x) || !valid_cell(y)) return false;
        const auto cell_x = static_cast<int>(std::floor(x));
        const auto cell_y = static_cast<int>(std::floor(y));
        const unsigned tile = clearance(cell_x, cell_y);
        if (tile < size.minimum_clearance) return false;
        const auto sub = tile - size.minimum_clearance;
        if (sub >= 4u) return true;
        const bool half_x = x - cell_x >= 0.5;
        const bool half_y = y - cell_y >= 0.5;
        if (half_x && half_y) return false;
        if (half_x) return sub == 1u || sub == 3u;
        if (half_y) return sub == 2u || sub == 3u;
        return sub == 0u;
    };

    [[nodiscard]] bool walk(Cell from, Cell to, Clearance clearance) const noexcept {
        return traverse(from, to, clearance) || traverse(to, from, clearance);
    }

    [[nodiscard]] bool valid() const noexcept { return step && separated && footprint; }

private:
    bool traverse(Cell pos, Cell goal, Clearance clearance) const noexcept {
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
