#pragma once

// Persistent per-world party state for the modern rules. Stable numeric IDs and
// variable-length records replace the retail fixed slots; classic stock records
// keep their original numeric values (member 0 is young Ryu, item 0 is empty).
// The live value belongs to the world state; this header is a
// plain value type with no engine or host dependency.

#include <bof3/assets/schema/types.hpp>
#include <bof3/systems/party/character_stats.hpp>
#include <bof3/systems/party/inventory_rules.hpp>
#include <bof3/systems/party/roster.hpp>
#include <bof3/systems/party/vitals.hpp>

#include <algorithm>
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

} // namespace internal

struct PartyEquipment {
    StableID weapon{};
    std::vector<StableID> armor;
    std::vector<StableID> accessories;

    bool operator==(const PartyEquipment&) const = default;
};

struct PartyInventory {
    using Quantity = InventoryRules::Quantity;

    std::vector<StableID> ids;
    std::vector<Quantity> quantities;

    [[nodiscard]] bool Valid() const noexcept {
        if (ids.size() != quantities.size()) return false;
        for (usize i = 0; i < ids.size(); ++i) {
            if (!ids[i] || !quantities[i]) return false;
        }
        return internal::UniqueIds(ids);
    }

    bool operator==(const PartyInventory&) const = default;
};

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
};

struct PartyState {
    using Quantity = InventoryRules::Quantity;

    std::vector<PartyMember> members;
    std::vector<StableID> field_order;
    std::vector<StableID> battle_order;
    PartyInventory inventory;
    InventoryRules::Wallet wallet{};

    [[nodiscard]] const PartyMember* find(StableID id) const noexcept {
        const auto match = std::ranges::find(members, id, &PartyMember::id);
        return match == members.end() ? nullptr : &*match;
    }

    [[nodiscard]] bool Valid() const {
        if (!inventory.Valid()) return false;
        return MembersValid() && OrdersValid();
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
