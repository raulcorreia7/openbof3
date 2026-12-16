#pragma once

#include <algorithm>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <span>

namespace bof3 {

// Character IDs and roster positions are distinct. Battle order can differ
// from field order, so a change must find the affected entry in both rows.
struct PartyRoster {
    enum class Placement : std::uint8_t { Full, Appended, Replaced };

    template <std::unsigned_integral Id> struct Orders {
        std::span<Id> field;
        std::span<Id> battle;
        std::size_t active;
        Id empty;

        [[nodiscard]] constexpr bool valid() const noexcept {
            return field.size() == battle.size() && active <= field.size();
        }

        [[nodiscard]] static constexpr std::size_t count(std::span<const Id> row, Id vacant) noexcept {
            return static_cast<std::size_t>(std::ranges::find(row, vacant) - row.begin());
        }

        [[nodiscard]] constexpr bool remove(Id id, auto select, auto move) const {
            if (!valid() || !active) return false;
            const auto travel = field.first(active);
            const auto combat = battle.first(active);
            const auto leaving = std::ranges::find(travel, id);
            const auto counterpart = std::ranges::find(combat, id);
            if (leaving == travel.end() || counterpart == combat.end()) return false;
            std::move(counterpart + 1, combat.end(), counterpart);
            combat.back() = empty;
            *leaving = empty;
            // A pre-existing hole in field order also shifts the live actors.
            for (std::size_t i = 0; i + 1 < active; ++i) {
                if (field[i] != empty) continue;
                select(i);
                field[i] = field[i + 1];
                field[i + 1] = empty;
                move(i);
            }
            return true;
        }
    };

    bool (*replaceable)(std::uint64_t id, bool locked) noexcept = [](std::uint64_t, bool locked) noexcept {
        return !locked;
    };

    // An ordinary join requests the party screen when full. A forced addition
    // may replace the first unlocked member who also appears in battle order.
    template <std::unsigned_integral Id>
    [[nodiscard]] constexpr Placement add(Orders<Id> orders, Id id,
                                          std::span<const std::uint8_t> locked = {}) const noexcept {
        if (!orders.valid()) return Placement::Full;
        if (orders.active < orders.field.size()) {
            orders.field[orders.active] = id;
            orders.battle[orders.active] = id;
            return Placement::Appended;
        }
        if (locked.size() != orders.active) return Placement::Full;
        for (std::size_t i = 0; i < orders.active; ++i) {
            const Id current = orders.field[i];
            if (current == orders.empty || !replaceable(current, locked[i] != 0)) continue;
            const auto other = std::ranges::find(orders.battle, current);
            if (other == orders.battle.end()) continue;
            orders.field[i] = id;
            *other = id;
            return Placement::Replaced;
        }
        return Placement::Full;
    }

    unsigned (*formation)(std::size_t remaining, unsigned current) noexcept = [](std::size_t remaining,
                                                                                 unsigned current) noexcept {
        if (remaining == 1 || (remaining == 2 && current >= 3)) return 0u;
        return current;
    };

    bool (*can_follow)(unsigned mode, unsigned step, bool listed) noexcept =
        [](unsigned mode, unsigned, bool listed) noexcept { return mode != 2 || listed; };

    [[nodiscard]] bool valid() const noexcept { return replaceable && formation && can_follow; }
};

} // namespace bof3
