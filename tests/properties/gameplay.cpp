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

void CheckRoster(Random& rng) {
    constexpr unsigned kVacant = ~0u;
    using Roster = bof3::PartyRoster;
    const auto cap = static_cast<usize>(rng.Range(0, 3) == 0 ? rng.Range(1, 5) : rng.Range(256, 300));
    std::array<unsigned, kSlots> field{};
    std::array<unsigned, kSlots> battle{};
    field.fill(kVacant);
    battle.fill(kVacant);
    for (usize i = 0; i < cap; ++i) field[i] = battle[i] = static_cast<unsigned>(i + 1);
    for (usize i = cap; i > 1; --i) std::swap(battle[i - 1], battle[static_cast<usize>(rng.Range(0, i - 1))]);

    const Roster roster{};
    Roster::Orders<unsigned> orders{std::span(field.data(), cap), std::span(battle.data(), cap), cap, kVacant};
    Check(roster.Add(orders, 400000u) == Roster::Placement::Full, "roster full join rejected");

    std::array<u8, kSlots> locked{};
    locked.fill(1);
    const bool force = rng.Range(0, 1) == 0;
    const auto at = static_cast<usize>(rng.Range(0, cap - 1));
    if (force) locked[at] = 0;
    Check(roster.Add(orders, 400000u, std::span(locked.data(), cap)) ==
              (force ? Roster::Placement::Replaced : Roster::Placement::Full),
          "roster placement");
    if (force) {
        Check(field[at] == 400000u && std::ranges::count(battle, 400000u) == 1 &&
                  std::ranges::find(battle, static_cast<unsigned>(at + 1)) == battle.end(),
              "roster replacement");
    }

    const auto pos = static_cast<usize>(rng.Range(0, cap - 1));
    const auto leaving = field[pos];
    usize selects = 0;
    usize moves = 0;
    const bool removed = orders.Remove(leaving, [&](usize) { ++selects; }, [&](usize) { ++moves; });
    --orders.active;
    Check(removed && selects == cap - 1 - pos && moves == selects &&
              Roster::Orders<unsigned>::Count(field, kVacant) == orders.active &&
              Roster::Orders<unsigned>::Count(battle, kVacant) == orders.active &&
              std::ranges::find(field, leaving) == field.end() && std::ranges::find(battle, leaving) == battle.end(),
          "roster removal matches model");
    Check(roster.Add(orders, 500000u) == Roster::Placement::Appended && field[orders.active] == 500000u &&
              battle[orders.active] == 500000u,
          "removed roster accepts append");
}

template <std::unsigned_integral T> void CheckInventory(Random& rng) {
    using Result = bof3::InventoryRules::Result;
    constexpr auto kMax = static_cast<u64>(std::numeric_limits<T>::max());
    const auto cap = static_cast<usize>(rng.Range(0, 2) == 0 ? rng.Range(1, 8) : rng.Range(256, 300));
    std::array<T, kSlots> ids{};
    std::array<T, kSlots> qty{};
    std::array<u64, 16> totals{};
    u64 sum = 0;
    const bof3::InventoryRules rules{};
    const bof3::InventoryRules::Row<T> row{std::span(ids.data(), cap), std::span(qty.data(), cap)};
    auto qty_of = [&](T id) -> u64 {
        const auto at = std::ranges::find(row.ids, id);
        return at == row.ids.end() ? 0 : static_cast<u64>(qty[static_cast<usize>(at - row.ids.begin())]);
    };

    for (int step = 0; step < 6; ++step) {
        const auto id = static_cast<T>(rng.Range(1, 15));
        const auto held = totals[id];
        if (rng.Range(0, 1) == 0) {
            const auto amt = static_cast<u64>(rng.Range(1, 400));
            const auto lim =
                rng.Range(0, 1) == 0 ? held + amt : std::min(kMax, held + amt + static_cast<u64>(rng.Range(0, 400)));
            const auto free = std::ranges::find(row.ids, T{0});
            Result expected = Result::Inserted;
            if (std::ranges::find(row.ids, id) != row.ids.end()) {
                expected = Result::Applied;
            } else if (free == row.ids.end()) {
                expected = Result::Rejected;
            }
            if (expected != Result::Rejected) {
                totals[id] += amt;
                sum += amt;
            }
            Check(rules.Add(row, id, amt, lim) == expected && qty_of(id) == totals[id] &&
                      (expected != Result::Inserted || ids[static_cast<usize>(free - row.ids.begin())] == id),
                  "inventory add matches ledger");
        } else {
            const auto amt = rng.Range(0, 4) == 0 ? held + 1 : rng.Range(1, held ? held : u64{1});
            const bool ok = held >= amt;
            if (ok) {
                totals[id] -= amt;
                sum -= amt;
            }
            Check(rules.Remove(row, id, amt) == ok && qty_of(id) == totals[id] &&
                      (!(ok && amt == held) || std::ranges::find(row.ids, id) == row.ids.end()),
                  "inventory remove matches ledger");
        }
        u64 total = 0;
        for (usize i = 0; i < cap; ++i) total += qty[i];
        Check(total == sum, "inventory totals match ledger");
    }
}

void CheckStats(Random& rng) {
    using namespace bof3;
    constexpr auto kMax = std::numeric_limits<i64>::max();
    constexpr std::array<i64, 8> kSamples{0, 1, 255, 256, 300, 1'000'000, kMax / 2, kMax};
    auto pick = [&] { return kSamples[static_cast<usize>(rng.Range(0, static_cast<u64>(kSamples.size() - 1)))]; };
    CharacterStats stats{pick(), pick(), pick(), pick(), pick(), pick(), std::max<i64>(1, pick()), pick()};
    auto cap_for = [&](i64 v) {
        return rng.Range(0, 2) == 0 ? i64{0}
                                    : v + static_cast<i64>(std::min(rng.Range(0, 300), static_cast<u64>(kMax - v)));
    };
    const StatCaps caps{cap_for(stats.hp),      cap_for(stats.ap),        cap_for(stats.strength),
                        cap_for(stats.defense), cap_for(stats.agility),   cap_for(stats.intelligence),
                        cap_for(stats.level),   cap_for(stats.experience)};
    auto rand_gain = [&] { return StatGain{pick(), pick(), pick(), pick(), pick(), pick()}; };
    auto key = [](const CharacterStats& s) {
        return std::array{s.hp, s.ap, s.strength, s.defense, s.agility, s.intelligence, s.level, s.experience};
    };
    auto gkey = [](const StatGain& g) {
        return std::array{g.hp, g.ap, g.strength, g.defense, g.agility, g.intelligence};
    };
    auto grow = [&](i64& v, i64 g, i64 c) {
        const auto applied = std::min(g, c > 0 ? std::max<i64>(0, c - v) : kMax - v);
        v += applied;
        return applied;
    };
    auto model_gain = [&](CharacterStats& s, const StatGain& g) {
        return StatGain{grow(s.hp, g.hp, caps.hp),
                        grow(s.ap, g.ap, caps.ap),
                        grow(s.strength, g.strength, caps.strength),
                        grow(s.defense, g.defense, caps.defense),
                        grow(s.agility, g.agility, caps.agility),
                        grow(s.intelligence, g.intelligence, caps.intelligence)};
    };

    auto exp = stats;
    const auto gain = rand_gain();
    Check(gkey(ApplyGain(stats, gain, caps)) == gkey(model_gain(exp, gain)) && key(stats) == key(exp),
          "stats gain matches model");

    const auto amount = pick();
    exp = stats;
    const auto room = caps.experience > 0 ? std::max<i64>(0, caps.experience - exp.experience) : kMax - exp.experience;
    const auto xp = amount <= 0 ? i64{0} : std::min(amount, room);
    exp.experience += xp;
    Check(AddExperience(stats, amount, caps) == xp && key(stats) == key(exp), "stats experience matches model");

    const auto lg = rand_gain();
    exp = stats;
    const bool leveled = exp.level != kMax && (caps.level == 0 || exp.level < caps.level);
    if (leveled) {
        ++exp.level;
        (void)model_gain(exp, lg);
    }
    Check(LevelUp(stats, lg, caps) == leveled && key(stats) == key(exp), "stats level matches model");
}
} // namespace

namespace properties {
void CheckGameplay(Random& rng) {
    CheckRoster(rng);
    if (rng.Range(0, 1) == 0)
        CheckInventory<u16>(rng);
    else
        CheckInventory<u32>(rng);
    CheckStats(rng);
}
} // namespace properties
