#pragma once

// Persistent per-world party state for the modern rules. Stable numeric IDs and
// variable-length records replace the retail fixed slots; classic stock records
// keep their original numeric values (member 0 is young Ryu, item 0 is empty).
// The live value belongs to the world's EnTT registry context; this header is a
// plain value type with no engine or host dependency.

#include <bof3/assets/schema/types.hpp>
#include <bof3/systems/party/character_stats.hpp>
#include <bof3/systems/party/inventory_rules.hpp>
#include <bof3/systems/party/roster.hpp>
#include <bof3/systems/party/vitals.hpp>

#include <algorithm>
#include <limits>
#include <span>
#include <vector>

namespace bof3 {

using StableID = u64;

namespace internal {

[[nodiscard]] inline bool UniqueIds(std::span<const StableID> ids) noexcept {
    if (ids.size() < 2) return true;
    for (usize i = 0; i < ids.size(); ++i) {
        for (usize j = i + 1; j < ids.size(); ++j) {
            if (ids[i] == ids[j]) return false;
        }
    }
    return true;
}

[[nodiscard]] inline bool HasId(std::span<const StableID> ids, StableID id) noexcept {
    return std::ranges::find(ids, id) != ids.end();
}

[[nodiscard]] inline bool SameIds(std::span<const StableID> lhs, std::span<const StableID> rhs) noexcept {
    if (lhs.size() != rhs.size()) return false;
    return std::ranges::all_of(lhs, [rhs](StableID id) { return HasId(rhs, id); });
}

[[nodiscard]] inline StableID VacantId(std::span<const StableID> first, std::span<const StableID> second) noexcept {
    auto id = std::numeric_limits<StableID>::max();
    while (HasId(first, id) || HasId(second, id)) --id;
    return id;
}

[[nodiscard]] inline bool SameStats(const CharacterStats& lhs, const CharacterStats& rhs) noexcept {
    return lhs.hp == rhs.hp && lhs.ap == rhs.ap && lhs.strength == rhs.strength && lhs.defense == rhs.defense &&
           lhs.agility == rhs.agility && lhs.intelligence == rhs.intelligence && lhs.level == rhs.level &&
           lhs.experience == rhs.experience;
}

} // namespace internal

struct PartyEquipment {
    StableID weapon{};
    std::vector<StableID> armor;
    std::vector<StableID> accessories;

    [[nodiscard]] InventoryRules::Gear<StableID> Gear() const noexcept { return {weapon, armor, accessories}; }

    [[nodiscard]] InventoryRules::Quantity Count(InventoryRules::Group group, StableID item) const noexcept {
        if (!item) return 0;
        return Gear().Count(group, item);
    }

    bool operator==(const PartyEquipment&) const = default;
};

struct PartyInventory {
    using Quantity = InventoryRules::Quantity;

    // Parallel rows stay directly usable as an InventoryRules::Row; empty slots
    // are compacted and never persisted.
    std::vector<StableID> ids;
    std::vector<Quantity> quantities;

    [[nodiscard]] InventoryRules::Row<StableID> Row() noexcept { return {ids, quantities}; }

    [[nodiscard]] bool Valid() const {
        if (ids.size() != quantities.size()) return false;
        for (usize i = 0; i < ids.size(); ++i) {
            if (!ids[i] || !quantities[i]) return false;
        }
        return internal::UniqueIds(ids);
    }

    [[nodiscard]] InventoryRules::Result Add(const InventoryRules& rules, StableID item, Quantity amount,
                                             Quantity limit = std::numeric_limits<Quantity>::max()) {
        if (!item || !amount) return InventoryRules::Result::Rejected;
        const auto match = std::ranges::find(ids, item);
        if (match == ids.end()) return AddNew(rules, item, amount, limit);
        const auto index = static_cast<usize>(match - ids.begin());
        const auto result = rules.Add(Row(), item, amount, limit);
        if (index < quantities.size() && !quantities[index]) Compact();
        return result;
    }

    [[nodiscard]] bool Remove(const InventoryRules& rules, StableID item, Quantity amount) {
        if (!rules.Remove(Row(), item, amount)) return false;
        Compact();
        return true;
    }

    [[nodiscard]] Quantity Count(StableID item) const noexcept {
        if (!item) return 0;
        const auto match = std::ranges::find(ids, item);
        if (match == ids.end()) return 0;
        const auto index = static_cast<usize>(match - ids.begin());
        return index < quantities.size() ? quantities[index] : 0;
    }

    bool operator==(const PartyInventory&) const = default;

private:
    [[nodiscard]] InventoryRules::Result AddNew(const InventoryRules& rules, StableID item, Quantity amount,
                                                Quantity limit) {
        ids.push_back(0);
        quantities.push_back(0);
        const auto result = rules.Add(Row(), item, amount, limit);
        if (result != InventoryRules::Result::Inserted) {
            // A provider can decline the new stack; discard its empty placeholder.
            ids.pop_back();
            quantities.pop_back();
        }
        return result;
    }

    void Compact() noexcept {
        if (ids.size() != quantities.size()) return;
        usize write = 0;
        for (usize read = 0; read < ids.size(); ++read) {
            if (!ids[read] || !quantities[read]) continue;
            if (write != read) {
                ids[write] = ids[read];
                quantities[write] = quantities[read];
            }
            ++write;
        }
        ids.resize(write);
        quantities.resize(write);
    }
};

// Current HP/AP gauges persist with the member while CharacterStats holds the
// capacities; adjustments use the shared Vitals rule.
struct PartyVitals {
    i64 health{};
    i64 ability{};

    [[nodiscard]] bool Valid() const noexcept { return health >= 0 && ability >= 0; }
    bool operator==(const PartyVitals&) const = default;
};

struct PartyMember {
    StableID id{};
    PartyEquipment equipment{};
    CharacterStats stats{};
    PartyVitals vitals{};

    [[nodiscard]] bool Valid() const noexcept {
        return stats.Valid() && vitals.Valid() && vitals.health <= stats.hp && vitals.ability <= stats.ap;
    }

    [[nodiscard]] Vitals::Result AdjustVitals(Vitals::Gauge gauge, Vitals::Action action, i64 amount,
                                              const Vitals& rules = {}) noexcept {
        if (gauge == Vitals::Gauge::Willpower) return {0, false};
        const bool health = gauge == Vitals::Gauge::Health;
        auto& current = health ? vitals.health : vitals.ability;
        const auto maximum = health ? stats.hp : stats.ap;
        const auto result = rules.update(Vitals::Change{gauge, action, current, maximum, amount});
        if (result.applied) current = result.value;
        return result;
    }

    bool operator==(const PartyMember& other) const {
        return id == other.id && equipment == other.equipment && internal::SameStats(stats, other.stats) &&
               vitals == other.vitals;
    }
};

struct PartyState {
    using Quantity = InventoryRules::Quantity;

    std::vector<PartyMember> members;
    std::vector<StableID> field_order;
    std::vector<StableID> battle_order;
    PartyInventory inventory;
    InventoryRules::Wallet wallet{};

    [[nodiscard]] PartyMember* find(StableID id) noexcept {
        const auto match = std::ranges::find(members, id, &PartyMember::id);
        return match == members.end() ? nullptr : &*match;
    }

    [[nodiscard]] const PartyMember* find(StableID id) const noexcept {
        const auto match = std::ranges::find(members, id, &PartyMember::id);
        return match == members.end() ? nullptr : &*match;
    }

    [[nodiscard]] bool Valid() const {
        if (!inventory.Valid()) return false;
        return MembersValid() && OrdersValid();
    }

    [[nodiscard]] InventoryRules::Result AddItem(StableID item, Quantity amount, const InventoryRules& rules = {},
                                                 Quantity limit = std::numeric_limits<Quantity>::max()) {
        return inventory.Add(rules, item, amount, limit);
    }

    [[nodiscard]] bool RemoveItem(StableID item, Quantity amount, const InventoryRules& rules = {}) {
        return inventory.Remove(rules, item, amount);
    }

    [[nodiscard]] Quantity ItemCount(StableID item) const noexcept { return inventory.Count(item); }

    void ReceiveZenny(Quantity amount, bool earned, const InventoryRules& rules = {}) noexcept {
        wallet = rules.receive_zenny(wallet, amount, earned);
    }

    [[nodiscard]] bool SpendZenny(Quantity amount, const InventoryRules& rules = {}) noexcept {
        const auto change = rules.spend_zenny(wallet.held, amount);
        if (!change.accepted) return false;
        wallet.held = change.quantity;
        return true;
    }

    // Removes an active member through PartyRoster order compaction, then
    // trims the vacant tail and erases the member record.
    template <class Select, class Move> [[nodiscard]] bool RemoveMember(StableID id, Select select, Move move) {
        const auto active = field_order.size();
        if (!active || active != battle_order.size() || find(id) == nullptr) return false;
        const auto empty = internal::VacantId(field_order, battle_order);
        PartyRoster::Orders<StableID> orders{field_order, battle_order, active, empty};
        if (!orders.Remove(id, select, move)) return false;
        field_order.pop_back();
        battle_order.pop_back();
        std::erase_if(members, [id](const PartyMember& member) { return member.id == id; });
        return true;
    }

    [[nodiscard]] bool RemoveMember(StableID id) {
        return RemoveMember(id, [](usize) {}, [](usize) {});
    }

    bool operator==(const PartyState& other) const {
        return members == other.members && field_order == other.field_order && battle_order == other.battle_order &&
               inventory == other.inventory && wallet.held == other.wallet.held && wallet.earned == other.wallet.earned;
    }

private:
    [[nodiscard]] bool MembersValid() const {
        std::vector<StableID> ids;
        ids.reserve(members.size());
        for (const auto& member : members) {
            if (!member.Valid()) return false;
            ids.push_back(member.id);
        }
        return internal::UniqueIds(ids);
    }

    [[nodiscard]] bool OrdersValid() const {
        if (field_order.size() != battle_order.size()) return false;
        if (!internal::UniqueIds(field_order) || !internal::UniqueIds(battle_order)) return false;
        if (!internal::SameIds(field_order, battle_order)) return false;
        return AllOwned(field_order) && AllOwned(battle_order);
    }

    [[nodiscard]] bool AllOwned(std::span<const StableID> order) const noexcept {
        return std::ranges::all_of(order, [this](StableID id) { return find(id) != nullptr; });
    }
};

} // namespace bof3
