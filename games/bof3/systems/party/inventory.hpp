#pragma once

// Hybrid unbounded inventory combining plain stacks, unique item entities, and extensible gear slots.

#include <bof3/systems/party/stats.hpp>
#include <engine/core/memory/small_vector.hpp>
#include <engine/core/strings.hpp>
#include <engine/sim/entity_store.hpp>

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
    sim::Entity item_entity = sim::kNullEntity;
};

// Arbitrary named equipment slots (mods may define new slots without any fixed cap).
struct EquippedGear {
    ::core::SmallVector<EquippedEntry, kInlineGearSlotCapacity> slots;

    [[nodiscard]] sim::Entity find(::core::StrID slot_id) const noexcept;
};

struct Inventory {
    i64 currency = 0;
    ::core::SmallVector<ItemStack, kInlineInventoryCapacity> stacks;
    ::core::SmallVector<sim::Entity, kInlineInventoryCapacity> unique_items;
};

// Adds stackable quantity, returning the actual amount added (unlimited when cap == 0).
i64 AddStack(Inventory& inventory, ::core::StrID item_id, i64 quantity, i64 max_stack = kUnboundStackCap);

// Removes stackable quantity if available, returning true on success.
bool RemoveStack(Inventory& inventory, ::core::StrID item_id, i64 quantity);

// Queries current count of a stackable item ID.
[[nodiscard]] i64 StackCount(const Inventory& inventory, ::core::StrID item_id) noexcept;

// Spawns a unique item entity in the registry and appends its handle to inventory.
sim::Entity CreateUniqueItem(sim::EntityStore& reg, Inventory& inventory, const UniqueItem& spec);

// Equips a unique item entity from inventory into slot_id, replacing any prior item in that slot.
bool EquipUniqueItem(sim::EntityStore& reg, sim::Entity actor, Inventory& inventory, ::core::StrID slot_id,
                     sim::Entity item_entity);

// Unequips slot_id, detaches its stat modifiers, and returns the item entity to inventory.
Opt<sim::Entity> UnequipSlot(sim::EntityStore& reg, sim::Entity actor, Inventory& inventory, ::core::StrID slot_id);

// Deterministically sorts stackable items by ID hash and unique items by prototype/name.
void SortInventory(Inventory& inventory, const sim::EntityStore* reg = nullptr);

} // namespace bof3::party
