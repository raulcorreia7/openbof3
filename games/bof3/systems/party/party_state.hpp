#pragma once

// Persistent per-world party state for the modern rules. Stable numeric IDs and
// variable-length records replace the retail fixed slots; classic stock records
// keep their original numeric values (member 0 is young Ryu, item 0 is empty).
// The live value belongs to the world's EntityStore registry context; this header is a
// plain value type with no engine or host dependency.

#include <bof3/assets/schema/types.hpp>
#include <bof3/systems/party/character_stats.hpp>
#include <bof3/systems/party/inventory_rules.hpp>
#include <bof3/systems/party/roster.hpp>
#include <bof3/systems/party/vitals.hpp>

#include <limits>
#include <span>
#include <vector>

namespace bof3 {

using StableID = u64;

namespace internal {

[[nodiscard]] bool UniqueIds(std::span<const StableID> ids) noexcept;
[[nodiscard]] bool HasId(std::span<const StableID> ids, StableID id) noexcept;
[[nodiscard]] bool SameIds(std::span<const StableID> lhs, std::span<const StableID> rhs) noexcept;
[[nodiscard]] StableID VacantId(std::span<const StableID> first, std::span<const StableID> second) noexcept;
[[nodiscard]] bool SameStats(const CharacterStats& lhs, const CharacterStats& rhs) noexcept;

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

    [[nodiscard]] bool Valid() const;
    [[nodiscard]] InventoryRules::Result Add(const InventoryRules& rules, StableID item, Quantity amount,
                                             Quantity limit = std::numeric_limits<Quantity>::max());
    [[nodiscard]] bool Remove(const InventoryRules& rules, StableID item, Quantity amount);
    [[nodiscard]] Quantity Count(StableID item) const noexcept;

    bool operator==(const PartyInventory&) const = default;

private:
    [[nodiscard]] InventoryRules::Result AddNew(const InventoryRules& rules, StableID item, Quantity amount,
                                                Quantity limit);
    void Compact() noexcept;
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
                                              const Vitals& rules = {}) noexcept;

    bool operator==(const PartyMember& other) const;
};

struct PartyState {
    using Quantity = InventoryRules::Quantity;

    std::vector<PartyMember> members;
    std::vector<StableID> field_order;
    std::vector<StableID> battle_order;
    PartyInventory inventory;
    InventoryRules::Wallet wallet{};

    [[nodiscard]] PartyMember* find(StableID id) noexcept;
    [[nodiscard]] const PartyMember* find(StableID id) const noexcept;
    [[nodiscard]] bool Valid() const;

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

    [[nodiscard]] bool SpendZenny(Quantity amount, const InventoryRules& rules = {}) noexcept;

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

    bool operator==(const PartyState& other) const;

private:
    [[nodiscard]] bool MembersValid() const;
    [[nodiscard]] bool OrdersValid() const;
    [[nodiscard]] bool AllOwned(std::span<const StableID> order) const noexcept;
};

} // namespace bof3
