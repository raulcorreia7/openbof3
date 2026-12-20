#pragma once

#include <algorithm>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <span>
#include <utility>

namespace bof3 {

// Character IDs and roster positions are distinct. Battle order can differ
// from field order, so a change must find the affected entry in both rows.
struct PartyRoster {
    enum class Placement : std::uint8_t { Full, Appended, Replaced };

    template <std::unsigned_integral Id> struct Orders {
        std::span<Id> field;
        std::span<Id> battle;
        std::size_t active{};
        Id empty{};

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

    struct Transfer {
        bool placement, command;
    };
    Transfer (*transfer)(std::uint64_t, std::uint64_t, bool) noexcept =
        [](std::uint64_t, std::uint64_t, bool hold_position) noexcept { return Transfer{!hold_position, true}; };

    // Leader changes retain the actor's location. Scene staging carries it with
    // the character. Neither operation moves the rest of the task or the save.
    template <class Row> constexpr void exchange(Row& first, Row& second, bool hold_position) const noexcept {
        const auto parts = transfer(first.character, second.character, hold_position);
        std::swap(first.character, second.character);
        if (parts.placement) std::swap(first.placement, second.placement);
        if (parts.command) std::swap(first.command, second.command);
    }

    enum class Surprise : std::uint8_t { Neither, Party, Enemy };
    struct Initiative {
        std::size_t minimum_rolls{5};
        unsigned vacant_chance{50};
        bool (*success)(unsigned chance, unsigned draw) noexcept = [](unsigned chance, unsigned draw) noexcept {
            return draw <= chance;
        };
        Surprise (*result)(std::size_t wins, std::size_t rolls) noexcept = [](std::size_t wins,
                                                                              std::size_t rolls) noexcept {
            if (rolls && wins == rolls) return Surprise::Party;
            return rolls && !wins ? Surprise::Enemy : Surprise::Neither;
        };

        // Empty positions still consume a draw. Marker allocation happens
        // before the next draw and cannot change the outcome.
        [[nodiscard]] Surprise roll(std::size_t active, auto draw, auto chance, auto mark) const {
            const auto rolls = std::max(active, minimum_rolls);
            std::size_t wins = 0;
            for (std::size_t i = 0; i < rolls; ++i) {
                const auto sample = draw();
                if (!success(i < active ? chance(i) : vacant_chance, sample)) continue;
                if (i < active) mark(i);
                ++wins;
            }
            return result(wins, rolls);
        }
    } initiative;

    [[nodiscard]] bool valid() const noexcept {
        return replaceable && formation && can_follow && transfer && initiative.success && initiative.result;
    }
};

} // namespace bof3
