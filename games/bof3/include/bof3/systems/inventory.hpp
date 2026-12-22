#pragma once

// Hybrid unbounded inventory combining plain stacks, unique item entities, and extensible gear slots.

#include <bof3/systems/stats.hpp>
#include <engine/base/containers/small_vector.hpp>
#include <engine/base/strings.hpp>

#include <entt/entity/registry.hpp>

namespace bof3::systems {

constexpr i64 kUnboundStackCap = 0;
constexpr i64 kDefaultItemLevel = 1;
constexpr usize kInlineAffixCapacity = 4u;
constexpr usize kInlineItemModCapacity = 8u;
constexpr usize kInlineGearSlotCapacity = 8u;
constexpr usize kInlineInventoryCapacity = 16u;

struct ItemStack {
    core::StrID item_id{};
    i64 quantity = 0;
    i64 max_stack = kUnboundStackCap;
};

struct UniqueItem {
    core::StrID prototype_id{};
    Str display_name;
    i64 item_level = kDefaultItemLevel;
    core::SmallVector<core::StrID, kInlineAffixCapacity> affix_ids;
    core::SmallVector<StatModifier, kInlineItemModCapacity> rolled_modifiers;
};

struct EquippedEntry {
    core::StrID slot_id{};
    entt::entity item_entity = entt::null;
};

// Arbitrary named equipment slots (mods may define new slots without any fixed cap).
struct EquippedGear {
    core::SmallVector<EquippedEntry, kInlineGearSlotCapacity> slots;

    [[nodiscard]] entt::entity find(core::StrID slot_id) const noexcept;
};

struct Inventory {
    i64 currency = 0;
    core::SmallVector<ItemStack, kInlineInventoryCapacity> stacks;
    core::SmallVector<entt::entity, kInlineInventoryCapacity> unique_items;
};

// Adds stackable quantity, returning the actual amount added (unlimited when cap == 0).
i64 add_stack(Inventory& inventory, core::StrID item_id, i64 quantity, i64 max_stack = kUnboundStackCap);

// Removes stackable quantity if available, returning true on success.
bool remove_stack(Inventory& inventory, core::StrID item_id, i64 quantity);

// Queries current count of a stackable item ID.
[[nodiscard]] i64 stack_count(const Inventory& inventory, core::StrID item_id) noexcept;

// Spawns a unique item entity in the registry and appends its handle to inventory.
entt::entity create_unique_item(entt::registry& reg, Inventory& inventory, const UniqueItem& spec);

// Equips a unique item entity from inventory into slot_id, replacing any prior item in that slot
// and applying rolled modifiers via child StatModifier entities.
bool equip_unique_item(entt::registry& reg, entt::entity actor, Inventory& inventory, core::StrID slot_id,
                       entt::entity item_entity);

// Unequips slot_id, detaches its stat modifiers, and returns the item entity to inventory.
Opt<entt::entity> unequip_slot(entt::registry& reg, entt::entity actor, Inventory& inventory, core::StrID slot_id);

} // namespace bof3::systems
