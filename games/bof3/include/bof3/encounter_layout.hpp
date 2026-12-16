#pragma once

#include <cstddef>
#include <span>

namespace bof3 {

// Layout distances are in map cells. Each world can tune the placement
// search without changing its table of authored formation offsets.
struct EncounterLayout {
    struct Point {
        double x, y;
        constexpr Point operator+(Point other) const noexcept { return {x + other.x, y + other.y}; }
    };
    unsigned roll_sides{16};
    unsigned probes_per_axis{8};
    double enemy_advance{5};
    double spacing{0.5};

    [[nodiscard]] unsigned pick(unsigned draw, auto weight, auto row_count, auto project) const {
        const unsigned roll = draw % roll_sides + 1;
        unsigned sum = 0;
        unsigned index = 0;
        do {
            sum = project(sum + weight(index));
            if (sum >= roll) return index;
            ++index;
        } while (index < row_count());
        return 0;
    }

    [[nodiscard]] bool spawn(unsigned chance, unsigned draw) const noexcept { return draw % roll_sides < chance; }

    // Large footprints place first. Preserve party order for equal footprints.
    template <class Index> [[nodiscard]] static bool prioritize(std::span<Index> order, auto large) {
        std::size_t next = 0;
        bool moved = false;
        for (std::size_t i = 0; i < order.size(); ++i) {
            const auto slot = order[i];
            if (!large(slot)) continue;
            for (auto j = i; j > next; --j) order[j] = order[j - 1];
            order[next] = slot;
            moved |= next != i;
            ++next;
        }
        return moved;
    }

    [[nodiscard]] static constexpr Point rotate(Point offset, unsigned from, unsigned to) noexcept {
        for (unsigned turns = (to - from) % 4; turns; --turns) offset = {offset.y, -offset.x};
        return offset;
    }

    [[nodiscard]] bool party(Point& at, Point origin, Point offset, unsigned facing, bool horizontal,
                             auto clear) const {
        const auto start = origin + rotate(offset, facing, 2);
        const auto toward = [this](double n) {
            if (n == 0) return 0.0;
            return n < 0 ? spacing : -spacing;
        };
        const auto step = rotate({toward(offset.x), toward(offset.y)}, facing, 2);
        for (unsigned axis = 0; axis < 2; ++axis) {
            at = start;
            for (unsigned i = 0; i < probes_per_axis; ++i) {
                if (clear(at)) return true;
                if (horizontal)
                    at.x += step.x;
                else
                    at.y += step.y;
            }
            horizontal = !horizontal;
        }
        return false;
    }

    [[nodiscard]] bool enemy(Point origin, Point offset, unsigned facing, unsigned probes, auto spiral,
                             auto clear) const {
        offset.x += enemy_advance;
        const auto start = origin + rotate(offset, facing, 0);
        for (unsigned i = 0; i < probes; ++i) {
            const auto delta = spiral(i);
            if (clear(start + Point{spacing * delta.x, spacing * delta.y})) return true;
        }
        return false;
    }

    // Party members compare against all placed slots. Enemies compare only
    // against earlier entries because later entries are still pending.
    [[nodiscard]] static bool clear(unsigned slot, unsigned end, auto occupied, auto separated) {
        for (unsigned i = 0; i < end; ++i)
            if (i != slot && occupied(i) && !separated(i)) return false;
        return true;
    }
};

} // namespace bof3
