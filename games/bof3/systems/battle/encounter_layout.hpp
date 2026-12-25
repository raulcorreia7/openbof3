#pragma once

#include <bof3/assets/schema/types.hpp>

#include <span>

namespace bof3 {

// Layout distances are in map cells. Each world can tune the placement
// search without changing its table of authored formation offsets.
struct EncounterLayout {
    struct Point {
        f64 x, y;
        constexpr Point operator+(Point other) const noexcept { return {x + other.x, y + other.y}; }
    };
    static constexpr u32 kDefaultRollSides = 16u;
    static constexpr u32 kDefaultProbesPerAxis = 8u;
    static constexpr f64 kDefaultEnemyAdvance = 5.0;
    static constexpr u32 kQuarterTurnCount = 4u;

    u32 roll_sides{kDefaultRollSides};
    u32 probes_per_axis{kDefaultProbesPerAxis};
    f64 enemy_advance{kDefaultEnemyAdvance};
    f64 spacing{0.5};

    [[nodiscard]] u32 Pick(u32 draw, auto weight, auto row_count, auto project) const {
        const u32 roll = draw % roll_sides + 1;
        u32 sum = 0;
        u32 index = 0;
        do {
            sum = project(sum + weight(index));
            if (sum >= roll) return index;
            ++index;
        } while (index < row_count());
        return 0;
    }

    [[nodiscard]] bool Spawn(u32 chance, u32 draw) const noexcept { return draw % roll_sides < chance; }

    // Large footprints place first. Preserve party order for equal footprints.
    template <class Index> [[nodiscard]] static bool Prioritize(std::span<Index> order, auto large) {
        usize next = 0;
        bool moved = false;
        for (usize i = 0; i < order.size(); ++i) {
            const auto slot = order[i];
            if (!large(slot)) continue;
            for (auto j = i; j > next; --j) order[j] = order[j - 1];
            order[next] = slot;
            moved |= next != i;
            ++next;
        }
        return moved;
    }

    [[nodiscard]] static constexpr Point Rotate(Point offset, u32 from, u32 to) noexcept {
        for (u32 turns = (to - from) % kQuarterTurnCount; turns; --turns) offset = {offset.y, -offset.x};
        return offset;
    }

    [[nodiscard]] bool Party(Point& at, Point origin, Point offset, u32 facing, bool horizontal, auto clear) const {
        const auto start = origin + Rotate(offset, facing, 2);
        const auto toward = [this](f64 n) {
            if (n == 0) return 0.0;
            return n < 0 ? spacing : -spacing;
        };
        const auto step = Rotate({toward(offset.x), toward(offset.y)}, facing, 2);
        for (u32 axis = 0; axis < 2; ++axis) {
            at = start;
            for (u32 i = 0; i < probes_per_axis; ++i) {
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

    [[nodiscard]] bool Enemy(Point origin, Point offset, u32 facing, u32 probes, auto spiral, auto clear) const {
        offset.x += enemy_advance;
        const auto start = origin + Rotate(offset, facing, 0);
        for (u32 i = 0; i < probes; ++i) {
            const auto delta = spiral(i);
            if (clear(start + Point{spacing * delta.x, spacing * delta.y})) return true;
        }
        return false;
    }

    // Party members compare against all placed slots. Enemies compare only
    // against earlier entries because later entries are still pending.
    [[nodiscard]] static bool clear(u32 slot, u32 end, auto occupied, auto separated) {
        for (u32 i = 0; i < end; ++i)
            if (i != slot && occupied(i) && !separated(i)) return false;
        return true;
    }
};

} // namespace bof3
