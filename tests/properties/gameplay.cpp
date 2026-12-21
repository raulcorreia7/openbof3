#include <bof3/character_stats.hpp>
#include <bof3/inventory_rules.hpp>
#include <bof3/roster.hpp>

#include "trial.hpp"

#include <algorithm>
#include <array>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <span>
#include <utility>

namespace {

using properties::check;
using properties::Random;

constexpr std::size_t kSlots = 320;

void check_roster(Random& random) {
    constexpr unsigned vacant = ~0u;
    using Roster = bof3::PartyRoster;
    const auto capacity =
        static_cast<std::size_t>(random.range(0, 3) == 0 ? random.range(1, 5) : random.range(256, 300));
    std::array<unsigned, kSlots> field{};
    std::array<unsigned, kSlots> battle{};
    field.fill(vacant);
    battle.fill(vacant);
    for (std::size_t i = 0; i < capacity; ++i) field[i] = battle[i] = static_cast<unsigned>(i + 1);
    for (std::size_t i = capacity; i > 1; --i)
        std::swap(battle[i - 1], battle[static_cast<std::size_t>(random.range(0, i - 1))]);
    const Roster roster{};
    Roster::Orders<unsigned> orders{std::span(field.data(), capacity), std::span(battle.data(), capacity), capacity,
                                    vacant};
    check(roster.add(orders, 400000u) == Roster::Placement::Full, "roster full join rejected");
    std::array<std::uint8_t, kSlots> locked{};
    locked.fill(1);
    const bool force = random.range(0, 1) == 0;
    const auto at = static_cast<std::size_t>(random.range(0, capacity - 1));
    if (force) locked[at] = 0;
    const auto placed = roster.add(orders, 400000u, std::span(locked.data(), capacity));
    check(placed == (force ? Roster::Placement::Replaced : Roster::Placement::Full), "roster placement");
    if (force)
        check(field[at] == 400000u && std::ranges::count(battle, 400000u) == 1 &&
                  std::ranges::find(battle, static_cast<unsigned>(at + 1)) == battle.end(),
              "roster replacement");
    const auto pos = static_cast<std::size_t>(random.range(0, capacity - 1));
    const auto leaving = field[pos];
    std::size_t selects = 0;
    std::size_t moves = 0;
    const bool removed = orders.remove(leaving, [&](std::size_t) { ++selects; }, [&](std::size_t) { ++moves; });
    --orders.active;
    check(removed && selects == capacity - 1 - pos && moves == selects &&
              Roster::Orders<unsigned>::count(field, vacant) == orders.active &&
              Roster::Orders<unsigned>::count(battle, vacant) == orders.active &&
              std::ranges::find(field, leaving) == field.end() && std::ranges::find(battle, leaving) == battle.end(),
          "roster removal matches model");
    check(roster.add(orders, 500000u) == Roster::Placement::Appended && field[orders.active] == 500000u &&
              battle[orders.active] == 500000u,
          "removed roster accepts append");
}

template <std::unsigned_integral T> void check_inventory(Random& random) {
    using Result = bof3::InventoryRules::Result;
    const auto capacity =
        static_cast<std::size_t>(random.range(0, 2) == 0 ? random.range(1, 8) : random.range(256, 300));
    std::array<T, kSlots> ids{};
    std::array<T, kSlots> quantities{};
    std::array<std::uint64_t, 16> totals{};
    std::uint64_t sum = 0;
    const bof3::InventoryRules rules{};
    const bof3::InventoryRules::Row<T> row{std::span(ids.data(), capacity), std::span(quantities.data(), capacity)};
    const auto id_span = std::span(ids.data(), capacity);
    constexpr auto kMax = static_cast<std::uint64_t>(std::numeric_limits<T>::max());
    const auto qty_of = [&](T id) -> std::uint64_t {
        const auto at = std::ranges::find(id_span, id);
        return at == id_span.end()
                   ? 0
                   : static_cast<std::uint64_t>(quantities[static_cast<std::size_t>(at - id_span.begin())]);
    };
    for (int step = 0; step < 6; ++step) {
        const auto id = static_cast<T>(random.range(1, 15));
        if (random.range(0, 1) == 0) {
            const auto held = totals[id];
            const auto amount = static_cast<std::uint64_t>(random.range(1, 400));
            const auto limit = random.range(0, 1) == 0
                                   ? held + amount
                                   : std::min(kMax, held + amount + static_cast<std::uint64_t>(random.range(0, 400)));
            const auto matched = std::ranges::find(id_span, id) != id_span.end();
            const auto free = std::ranges::find(id_span, T{0});
            const auto free_at = static_cast<std::size_t>(free - id_span.begin());
            const auto on_new = free == id_span.end() ? Result::Rejected : Result::Inserted;
            const auto expected = matched ? Result::Applied : on_new;
            const bool accepted = expected != Result::Rejected;
            totals[id] += accepted ? amount : 0;
            sum += accepted ? amount : 0;
            check(rules.add(row, id, amount, limit) == expected && qty_of(id) == totals[id] &&
                      (expected != Result::Inserted || ids[free_at] == id),
                  "inventory add matches ledger");
        } else {
            const auto held = totals[id];
            const auto amount = random.range(0, 4) == 0 ? held + 1 : random.range(1, held ? held : std::uint64_t{1});
            const bool expected = held >= amount;
            totals[id] -= expected ? amount : 0;
            sum -= expected ? amount : 0;
            check(rules.remove(row, id, amount) == expected && qty_of(id) == totals[id] &&
                      (!(expected && amount == held) || std::ranges::find(id_span, id) == id_span.end()),
                  "inventory remove matches ledger");
        }
        std::uint64_t total = 0;
        for (std::size_t i = 0; i < capacity; ++i) total += quantities[i];
        check(total == sum, "inventory totals match ledger");
    }
}

void check_stats(Random& random) {
    using bof3::CharacterStats;
    using bof3::StatCaps;
    using bof3::StatGain;
    constexpr auto kMax = std::numeric_limits<std::int64_t>::max();
    constexpr std::array<std::int64_t, 8> kSamples{0, 1, 255, 256, 300, 1'000'000, kMax / 2, kMax};
    const auto pick = [&] {
        return kSamples[static_cast<std::size_t>(random.range(0, static_cast<std::uint64_t>(kSamples.size() - 1)))];
    };
    CharacterStats stats{pick(), pick(), pick(), pick(), pick(), pick(), std::max<std::int64_t>(1, pick()), pick()};
    const auto cap_for = [&](std::int64_t value) {
        if (random.range(0, 2) == 0) return std::int64_t{0};
        const auto delta = std::min(random.range(0, 300), static_cast<std::uint64_t>(kMax - value));
        return value + static_cast<std::int64_t>(delta);
    };
    const StatCaps caps{cap_for(stats.hp),      cap_for(stats.ap),        cap_for(stats.strength),
                        cap_for(stats.defense), cap_for(stats.agility),   cap_for(stats.intelligence),
                        cap_for(stats.level),   cap_for(stats.experience)};
    const auto random_gain = [&] { return StatGain{pick(), pick(), pick(), pick(), pick(), pick()}; };
    const auto key = [](const CharacterStats& value) {
        return std::array{value.hp,      value.ap,           value.strength, value.defense,
                          value.agility, value.intelligence, value.level,    value.experience};
    };
    const auto gain_key = [](const StatGain& value) {
        return std::array{value.hp, value.ap, value.strength, value.defense, value.agility, value.intelligence};
    };
    const auto grow = [&](std::int64_t& value, std::int64_t gain, std::int64_t cap) {
        const auto room = cap > 0 ? std::max<std::int64_t>(0, cap - value) : kMax - value;
        const auto applied = std::min(gain, room);
        value += applied;
        return applied;
    };
    const auto model_gain = [&](CharacterStats& value, const StatGain& gain, const StatCaps& limits) {
        return StatGain{grow(value.hp, gain.hp, limits.hp),
                        grow(value.ap, gain.ap, limits.ap),
                        grow(value.strength, gain.strength, limits.strength),
                        grow(value.defense, gain.defense, limits.defense),
                        grow(value.agility, gain.agility, limits.agility),
                        grow(value.intelligence, gain.intelligence, limits.intelligence)};
    };

    auto expected = stats;
    const auto gain = random_gain();
    const auto applied = bof3::apply_gain(stats, gain, caps);
    const auto modeled = model_gain(expected, gain, caps);
    check(key(stats) == key(expected) && gain_key(applied) == gain_key(modeled), "stats gain matches model");
    const auto amount = pick();
    expected = stats;
    const auto room = caps.experience > 0 ? std::max<std::int64_t>(0, caps.experience - expected.experience)
                                          : kMax - expected.experience;
    const auto experience = amount <= 0 ? std::int64_t{0} : std::min(amount, room);
    expected.experience += experience;
    check(bof3::add_experience(stats, amount, caps) == experience && key(stats) == key(expected),
          "stats experience matches model");
    const auto level_gain = random_gain();
    expected = stats;
    const bool leveled = expected.level != kMax && (caps.level == 0 || expected.level < caps.level);
    if (leveled) {
        ++expected.level;
        model_gain(expected, level_gain, caps);
    }
    check(bof3::level_up(stats, level_gain, caps) == leveled && key(stats) == key(expected),
          "stats level matches model");
}

} // namespace

namespace properties {

void check_gameplay(Random& random) {
    check_roster(random);
    if (random.range(0, 1) == 0)
        check_inventory<std::uint16_t>(random);
    else
        check_inventory<std::uint32_t>(random);
    check_stats(random);
}

} // namespace properties
