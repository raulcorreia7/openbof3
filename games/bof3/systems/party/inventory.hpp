#pragma once

// Hybrid unbounded inventory combining plain stacks, SlotMap-owned unique items,
// and extensible named gear slots.

#include <bof3/systems/core/types.hpp>
#include <bof3/systems/party/stats.hpp>
#include <engine/core/memory/slot_map.hpp>
#include <engine/core/memory/small_vector.hpp>
#include <engine/core/strings.hpp>

namespace bof3::party {

constexpr i64 kUnboundStackCap = 0;
constexpr i64 kDefaultItemLevel = 1;
constexpr usize kInlineGearSlotCapacity = 8u;
constexpr usize kInlineInventoryCapacity = 16u;

struct ItemStack {
    ::core::StrID item_id{};
    i64 quantity = 0;
    i64 max_stack = kUnboundStackCap;
};

struct UniqueItem {
    ::core::StrID prototype_id{};
    Str display_name;
    i64 item_level = kDefaultItemLevel;
};

struct EquippedEntry {
    ::core::StrID slot_id{};
    UniqueItemId item_id = kInvalidUniqueItemId;
};

// Arbitrary named equipment slots (mods may define new slots without any fixed cap).
struct EquippedGear {
    ::core::SmallVector<EquippedEntry, kInlineGearSlotCapacity> slots{};

    [[nodiscard]] UniqueItemId Find(::core::StrID slot_id) const noexcept;
    [[nodiscard]] UniqueItemId find(::core::StrID slot_id) const noexcept { return Find(slot_id); }
};

struct Inventory {
    i64 currency = 0;
    ::core::SmallVector<ItemStack, kInlineInventoryCapacity> stacks{};
    ::core::memory::SlotMap<UniqueItem, UniqueItemTag> unique_items{};
    ::core::SmallVector<UniqueItemId, kInlineInventoryCapacity> carried_unique_items{};

    [[nodiscard]] UniqueItem* FindUnique(UniqueItemId id) noexcept { return unique_items.Find(id); }
    [[nodiscard]] const UniqueItem* FindUnique(UniqueItemId id) const noexcept { return unique_items.Find(id); }
    [[nodiscard]] bool ContainsUnique(UniqueItemId id) const noexcept { return unique_items.Contains(id); }
};

// Adds stackable quantity, returning the actual amount added (unlimited when cap == 0).
i64 AddStack(Inventory& inventory, ::core::StrID item_id, i64 quantity, i64 max_stack = kUnboundStackCap);

// Removes stackable quantity if available, returning true on success.
bool RemoveStack(Inventory& inventory, ::core::StrID item_id, i64 quantity);

// Queries current count of a stackable item ID.
[[nodiscard]] i64 StackCount(const Inventory& inventory, ::core::StrID item_id) noexcept;

// Allocates a unique item in `inventory.unique_items` and appends its handle to carried items.
UniqueItemId CreateUniqueItem(Inventory& inventory, const UniqueItem& spec);

// Equips a carried unique item from `inventory` into `slot_id`, replacing any prior item in that slot.
bool EquipUniqueItem(EquippedGear& gear, StatModifierList& mods, bool& dirty_stats, Inventory& inventory,
                     ::core::StrID slot_id, UniqueItemId item_id);

// Unequips `slot_id`, detaches its stat modifiers, and returns the item handle to `inventory`.
Opt<UniqueItemId> UnequipSlot(EquippedGear& gear, StatModifierList& mods, bool& dirty_stats, Inventory& inventory,
                              ::core::StrID slot_id);

} // namespace bof3::party
