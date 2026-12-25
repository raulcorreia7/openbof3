#include <bof3/systems/party/character_stats.hpp>
#include <bof3/systems/party/inventory_rules.hpp>
#include <bof3/systems/party/roster.hpp>
#include <engine/core/scalars.hpp>

#include "trial.hpp"

#include <algorithm>
#include <array>
#include <concepts>
#include <limits>
#include <span>
#include <utility>

namespace {
using core::i64;
using core::u16;
using core::u32;
using core::u64;
using core::u8;
using core::usize;

using properties::Check;
using properties::Random;

constexpr usize kSlots = 320;

void CheckRosterReplace(const bof3::PartyRoster& roster, bof3::PartyRoster::Orders<unsigned>& orders,
                        const std::array<unsigned, kSlots>& field, const std::array<unsigned, kSlots>& battle,
                        Random& random) {
    using Roster = bof3::PartyRoster;
    const auto capacity = orders.active;
    std::array<u8, kSlots> locked{};
    locked.fill(1);
    const bool force = random.Range(0, 1) == 0;
    const auto at = static_cast<usize>(random.Range(0, capacity - 1));
    if (force) locked[at] = 0;
    const auto placed = roster.Add(orders, 400000u, std::span(locked.data(), capacity));
    Check(placed == (force ? Roster::Placement::Replaced : Roster::Placement::Full), "roster placement");
    if (force) {
        Check(field[at] == 400000u && std::ranges::count(battle, 400000u) == 1 &&
                  std::ranges::find(battle, static_cast<unsigned>(at + 1)) == battle.end(),
              "roster replacement");
    }
}

void CheckRoster(Random& random) {
    constexpr unsigned kVacant = ~0u;
    using Roster = bof3::PartyRoster;
    const auto capacity = static_cast<usize>(random.Range(0, 3) == 0 ? random.Range(1, 5) : random.Range(256, 300));
    std::array<unsigned, kSlots> field{};
    std::array<unsigned, kSlots> battle{};
    field.fill(kVacant);
    battle.fill(kVacant);
    for (usize i = 0; i < capacity; ++i) field[i] = battle[i] = static_cast<unsigned>(i + 1);
    for (usize i = capacity; i > 1; --i) std::swap(battle[i - 1], battle[static_cast<usize>(random.Range(0, i - 1))]);
    const Roster roster{};
    Roster::Orders<unsigned> orders{std::span(field.data(), capacity), std::span(battle.data(), capacity), capacity,
                                    kVacant};
    Check(roster.Add(orders, 400000u) == Roster::Placement::Full, "roster full join rejected");
    CheckRosterReplace(roster, orders, field, battle, random);
    const auto pos = static_cast<usize>(random.Range(0, capacity - 1));
    const auto leaving = field[pos];
    usize selects = 0;
    usize moves = 0;
    const bool removed = orders.Remove(leaving, [&](usize) { ++selects; }, [&](usize) { ++moves; });
    --orders.active;
    Check(removed && selects == capacity - 1 - pos && moves == selects &&
              Roster::Orders<unsigned>::Count(field, kVacant) == orders.active &&
              Roster::Orders<unsigned>::Count(battle, kVacant) == orders.active &&
              std::ranges::find(field, leaving) == field.end() && std::ranges::find(battle, leaving) == battle.end(),
          "roster removal matches model");
    Check(roster.Add(orders, 500000u) == Roster::Placement::Appended && field[orders.active] == 500000u &&
              battle[orders.active] == 500000u,
          "removed roster accepts append");
}

template <std::unsigned_integral T> u64 QuantityOf(std::span<const T> id_span, const std::array<T, kSlots>& qty, T id) {
    const auto at = std::ranges::find(id_span, id);
    return at == id_span.end() ? 0 : static_cast<u64>(qty[static_cast<usize>(at - id_span.begin())]);
}

template <std::unsigned_integral T>
void StepInventoryAdd(const bof3::InventoryRules& rules, const bof3::InventoryRules::Row<T>& row,
                      std::array<T, kSlots>& ids, std::array<T, kSlots>& quantities, std::array<u64, 16>& totals,
                      u64& sum, T id, Random& random) {
    using Result = bof3::InventoryRules::Result;
    constexpr auto kMax = static_cast<u64>(std::numeric_limits<T>::max());
    const auto held = totals[id];
    const auto amount = static_cast<u64>(random.Range(1, 400));
    const auto limit = random.Range(0, 1) == 0 ? held + amount
                                               : std::min(kMax, held + amount + static_cast<u64>(random.Range(0, 400)));
    const auto matched = std::ranges::find(row.ids, id) != row.ids.end();
    const auto free = std::ranges::find(row.ids, T{0});
    const auto free_at = static_cast<usize>(free - row.ids.begin());
    const auto on_new = free == row.ids.end() ? Result::Rejected : Result::Inserted;
    const auto expected = matched ? Result::Applied : on_new;
    const bool accepted = expected != Result::Rejected;
    totals[id] += accepted ? amount : 0;
    sum += accepted ? amount : 0;
    Check(rules.Add(row, id, amount, limit) == expected && QuantityOf<T>(row.ids, quantities, id) == totals[id] &&
              (expected != Result::Inserted || ids[free_at] == id),
          "inventory add matches ledger");
}

template <std::unsigned_integral T>
void StepInventoryRemove(const bof3::InventoryRules& rules, const bof3::InventoryRules::Row<T>& row,
                         std::array<T, kSlots>& quantities, std::array<u64, 16>& totals, u64& sum, T id,
                         Random& random) {
    const auto held = totals[id];
    const auto amount = random.Range(0, 4) == 0 ? held + 1 : random.Range(1, held ? held : u64{1});
    const bool expected = held >= amount;
    totals[id] -= expected ? amount : 0;
    sum -= expected ? amount : 0;
    Check(rules.Remove(row, id, amount) == expected && QuantityOf<T>(row.ids, quantities, id) == totals[id] &&
              (!(expected && amount == held) || std::ranges::find(row.ids, id) == row.ids.end()),
          "inventory remove matches ledger");
}

template <std::unsigned_integral T> void CheckInventory(Random& random) {
    const auto capacity = static_cast<usize>(random.Range(0, 2) == 0 ? random.Range(1, 8) : random.Range(256, 300));
    std::array<T, kSlots> ids{};
    std::array<T, kSlots> quantities{};
    std::array<u64, 16> totals{};
    u64 sum = 0;
    const bof3::InventoryRules rules{};
    const bof3::InventoryRules::Row<T> row{std::span(ids.data(), capacity), std::span(quantities.data(), capacity)};
    for (int step = 0; step < 6; ++step) {
        const auto id = static_cast<T>(random.Range(1, 15));
        if (random.Range(0, 1) == 0)
            StepInventoryAdd<T>(rules, row, ids, quantities, totals, sum, id, random);
        else
            StepInventoryRemove<T>(rules, row, quantities, totals, sum, id, random);
        u64 total = 0;
        for (usize i = 0; i < capacity; ++i) total += quantities[i];
        Check(total == sum, "inventory totals match ledger");
    }
}

void CheckStats(Random& random) {
    using bof3::CharacterStats;
    using bof3::StatCaps;
    using bof3::StatGain;
    constexpr auto kMax = std::numeric_limits<i64>::max();
    constexpr std::array<i64, 8> kSamples{0, 1, 255, 256, 300, 1'000'000, kMax / 2, kMax};
    const auto pick = [&] {
        return kSamples[static_cast<usize>(random.Range(0, static_cast<u64>(kSamples.size() - 1)))];
    };
    CharacterStats stats{pick(), pick(), pick(), pick(), pick(), pick(), std::max<i64>(1, pick()), pick()};
    const auto cap_for = [&](i64 value) {
        if (random.Range(0, 2) == 0) return i64{0};
        const auto delta = std::min(random.Range(0, 300), static_cast<u64>(kMax - value));
        return value + static_cast<i64>(delta);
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
    const auto grow = [&](i64& value, i64 gain, i64 cap) {
        const auto room = cap > 0 ? std::max<i64>(0, cap - value) : kMax - value;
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
    const auto applied = bof3::ApplyGain(stats, gain, caps);
    const auto modeled = model_gain(expected, gain, caps);
    Check(key(stats) == key(expected) && gain_key(applied) == gain_key(modeled), "stats gain matches model");
    const auto amount = pick();
    expected = stats;
    const auto room =
        caps.experience > 0 ? std::max<i64>(0, caps.experience - expected.experience) : kMax - expected.experience;
    const auto experience = amount <= 0 ? i64{0} : std::min(amount, room);
    expected.experience += experience;
    Check(bof3::AddExperience(stats, amount, caps) == experience && key(stats) == key(expected),
          "stats experience matches model");
    const auto level_gain = random_gain();
    expected = stats;
    const bool leveled = expected.level != kMax && (caps.level == 0 || expected.level < caps.level);
    if (leveled) {
        ++expected.level;
        model_gain(expected, level_gain, caps);
    }
    Check(bof3::LevelUp(stats, level_gain, caps) == leveled && key(stats) == key(expected),
          "stats level matches model");
}

} // namespace

namespace properties {

void CheckGameplay(Random& random) {
    CheckRoster(random);
    if (random.Range(0, 1) == 0)
        CheckInventory<u16>(random);
    else
        CheckInventory<u32>(random);
    CheckStats(random);
}

} // namespace properties
