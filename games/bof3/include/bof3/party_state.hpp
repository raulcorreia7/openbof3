#pragma once

// Persistent per-world party state for the modern rules. Stable numeric IDs and
// variable-length records replace the retail fixed slots; legacy stock records
// keep their original numeric values (member 0 is young Ryu, item 0 is empty).
// The live value belongs to the world's EnTT registry context; this header is a
// plain value type with no engine or host dependency.

#include <bof3/character_stats.hpp>
#include <bof3/inventory_rules.hpp>
#include <bof3/roster.hpp>
#include <bof3/types.hpp>
#include <bof3/vitals.hpp>

#include <algorithm>
#include <limits>
#include <span>
#include <vector>

namespace bof3 {

using StableId = u64;

namespace detail {

[[nodiscard]] inline bool unique_ids(std::span<const StableId> ids) {
    if (ids.size() < 2) return true;
    std::vector<StableId> sorted(ids.begin(), ids.end());
    std::ranges::sort(sorted);
    return std::ranges::adjacent_find(sorted) == sorted.end();
}

[[nodiscard]] inline bool has_id(std::span<const StableId> ids, StableId id) noexcept {
    return std::ranges::find(ids, id) != ids.end();
}

[[nodiscard]] inline bool same_ids(std::span<const StableId> lhs, std::span<const StableId> rhs) noexcept {
    if (lhs.size() != rhs.size()) return false;
    for (const auto id : lhs) {
        if (!has_id(rhs, id)) return false;
    }
    return true;
}

[[nodiscard]] inline StableId vacant_id(std::span<const StableId> first, std::span<const StableId> second) noexcept {
    auto id = std::numeric_limits<StableId>::max();
    while (has_id(first, id) || has_id(second, id)) --id;
    return id;
}

[[nodiscard]] inline bool same_stats(const CharacterStats& lhs, const CharacterStats& rhs) noexcept {
    return lhs.hp == rhs.hp && lhs.ap == rhs.ap && lhs.strength == rhs.strength && lhs.defense == rhs.defense &&
           lhs.agility == rhs.agility && lhs.intelligence == rhs.intelligence && lhs.level == rhs.level &&
           lhs.experience == rhs.experience;
}

} // namespace detail

struct PartyEquipment {
    StableId weapon{};
    std::vector<StableId> armor;
    std::vector<StableId> accessories;

    [[nodiscard]] InventoryRules::Gear<StableId> gear() const noexcept { return {weapon, armor, accessories}; }

    [[nodiscard]] InventoryRules::Quantity count(InventoryRules::Group group, StableId item) const noexcept {
        if (!item) return 0;
        return gear().count(group, item);
    }

    bool operator==(const PartyEquipment&) const = default;
};

struct PartyInventory {
    using Quantity = InventoryRules::Quantity;

    // Parallel rows stay directly usable as an InventoryRules::Row; empty slots
    // are compacted and never persisted.
    std::vector<StableId> ids;
    std::vector<Quantity> quantities;

    [[nodiscard]] InventoryRules::Row<StableId> row() noexcept { return {ids, quantities}; }

    [[nodiscard]] bool valid() const {
        if (ids.size() != quantities.size()) return false;
        for (usize i = 0; i < ids.size(); ++i) {
            if (!ids[i] || !quantities[i]) return false;
        }
        return detail::unique_ids(ids);
    }

    [[nodiscard]] InventoryRules::Result add(const InventoryRules& rules, StableId item, Quantity amount,
                                             Quantity limit = std::numeric_limits<Quantity>::max()) {
        if (!item || !amount) return InventoryRules::Result::Rejected;
        const auto match = std::ranges::find(ids, item);
        if (match == ids.end()) return add_new(rules, item, amount, limit);
        const auto index = static_cast<usize>(match - ids.begin());
        const auto result = rules.add(row(), item, amount, limit);
        if (index < quantities.size() && !quantities[index]) compact();
        return result;
    }

    [[nodiscard]] bool remove(const InventoryRules& rules, StableId item, Quantity amount) {
        if (!rules.remove(row(), item, amount)) return false;
        compact();
        return true;
    }

    [[nodiscard]] Quantity count(StableId item) const noexcept {
        if (!item) return 0;
        const auto match = std::ranges::find(ids, item);
        if (match == ids.end()) return 0;
        const auto index = static_cast<usize>(match - ids.begin());
        return index < quantities.size() ? quantities[index] : 0;
    }

    bool operator==(const PartyInventory&) const = default;

private:
    [[nodiscard]] InventoryRules::Result add_new(const InventoryRules& rules, StableId item, Quantity amount,
                                                 Quantity limit) {
        ids.push_back(0);
        quantities.push_back(0);
        const auto result = rules.add(row(), item, amount, limit);
        if (result != InventoryRules::Result::Inserted) {
            // A provider can decline the new stack; discard its empty placeholder.
            ids.pop_back();
            quantities.pop_back();
        }
        return result;
    }

    void compact() noexcept {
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

    [[nodiscard]] bool valid() const noexcept { return health >= 0 && ability >= 0; }
    bool operator==(const PartyVitals&) const = default;
};

struct PartyMember {
    StableId id{};
    PartyEquipment equipment{};
    CharacterStats stats{};
    PartyVitals vitals{};

    [[nodiscard]] bool valid() const noexcept {
        return stats.valid() && vitals.valid() && vitals.health <= stats.hp && vitals.ability <= stats.ap;
    }

    [[nodiscard]] Vitals::Result adjust_vitals(Vitals::Gauge gauge, Vitals::Action action, i64 amount,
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
        return id == other.id && equipment == other.equipment && detail::same_stats(stats, other.stats) &&
               vitals == other.vitals;
    }
};

struct PartyState {
    using Quantity = InventoryRules::Quantity;

    std::vector<PartyMember> members;
    std::vector<StableId> field_order;
    std::vector<StableId> battle_order;
    PartyInventory inventory;
    InventoryRules::Wallet wallet{};

    [[nodiscard]] PartyMember* find(StableId id) noexcept {
        const auto match = std::ranges::find(members, id, &PartyMember::id);
        return match == members.end() ? nullptr : &*match;
    }

    [[nodiscard]] const PartyMember* find(StableId id) const noexcept {
        const auto match = std::ranges::find(members, id, &PartyMember::id);
        return match == members.end() ? nullptr : &*match;
    }

    [[nodiscard]] bool valid() const {
        if (!inventory.valid()) return false;
        return members_valid() && orders_valid();
    }

    [[nodiscard]] InventoryRules::Result add_item(StableId item, Quantity amount, const InventoryRules& rules = {},
                                                  Quantity limit = std::numeric_limits<Quantity>::max()) {
        return inventory.add(rules, item, amount, limit);
    }

    [[nodiscard]] bool remove_item(StableId item, Quantity amount, const InventoryRules& rules = {}) {
        return inventory.remove(rules, item, amount);
    }

    [[nodiscard]] Quantity item_count(StableId item) const noexcept { return inventory.count(item); }

    void receive_zenny(Quantity amount, bool earned, const InventoryRules& rules = {}) noexcept {
        wallet = rules.receive_zenny(wallet, amount, earned);
    }

    [[nodiscard]] bool spend_zenny(Quantity amount, const InventoryRules& rules = {}) noexcept {
        const auto change = rules.spend_zenny(wallet.held, amount);
        if (!change.accepted) return false;
        wallet.held = change.quantity;
        return true;
    }

    // Removes an active member through PartyRoster order compaction, then
    // trims the vacant tail and erases the member record.
    template <class Select, class Move> [[nodiscard]] bool remove_member(StableId id, Select select, Move move) {
        const auto active = field_order.size();
        if (!active || active != battle_order.size() || find(id) == nullptr) return false;
        const auto empty = detail::vacant_id(field_order, battle_order);
        PartyRoster::Orders<StableId> orders{field_order, battle_order, active, empty};
        if (!orders.remove(id, select, move)) return false;
        field_order.pop_back();
        battle_order.pop_back();
        std::erase_if(members, [id](const PartyMember& member) { return member.id == id; });
        return true;
    }

    [[nodiscard]] bool remove_member(StableId id) {
        return remove_member(id, [](usize) {}, [](usize) {});
    }

    bool operator==(const PartyState& other) const {
        return members == other.members && field_order == other.field_order && battle_order == other.battle_order &&
               inventory == other.inventory && wallet.held == other.wallet.held && wallet.earned == other.wallet.earned;
    }

private:
    [[nodiscard]] bool members_valid() const {
        std::vector<StableId> ids;
        ids.reserve(members.size());
        for (const auto& member : members) {
            if (!member.valid()) return false;
            ids.push_back(member.id);
        }
        return detail::unique_ids(ids);
    }

    [[nodiscard]] bool orders_valid() const {
        if (field_order.size() != battle_order.size()) return false;
        if (!detail::unique_ids(field_order) || !detail::unique_ids(battle_order)) return false;
        if (!detail::same_ids(field_order, battle_order)) return false;
        return all_owned(field_order) && all_owned(battle_order);
    }

    [[nodiscard]] bool all_owned(std::span<const StableId> order) const noexcept {
        for (const auto id : order) {
            if (find(id) == nullptr) return false;
        }
        return true;
    }
};

} // namespace bof3
