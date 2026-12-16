#pragma once

#include <utility>

namespace bof3 {

// Encounter placement checks an X-first path in both directions. This test
// reads the clearance grid only. It must never advance a scenario or actor.
struct FieldPath {
    struct Cell {
        int x{}, y{};
        bool operator==(const Cell&) const = default;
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

    [[nodiscard]] bool walk(Cell from, Cell to, Clearance clearance) const noexcept {
        return traverse(from, to, clearance) || traverse(to, from, clearance);
    }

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
