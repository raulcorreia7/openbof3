#include <bof3/systems/party/inventory.hpp>

#include <algorithm>
#include <array>
#include <format>

namespace bof3::party {

namespace {

constexpr std::array<StrView, kVitalItemCount> kVitalItemNames{{
    "Nothing",
    "Flier",
    "Wallet",
    "Egg",
    "Passport",
    "Guild Letter",
    "ID Card",
    "Guild Badge",
    "System Disk",
    "Memo",
    "Sea Charts",
    "Key",
    "Card Key A",
    "Card Key B",
    "Old Passport",
    "Fountain Pen",
}};

bool EraseCarriedUniqueItem(Inventory& inventory, UniqueItemId item_id) noexcept {
    for (usize i = 0u; i < inventory.carried_unique_items.size(); ++i) {
        if (inventory.carried_unique_items[i] == item_id) {
            inventory.carried_unique_items.erase(inventory.carried_unique_items.begin() + static_cast<isize>(i));
            return true;
        }
    }
    return false;
}

} // namespace

StrView VitalItemName(u32 vital_id) noexcept {
    return vital_id < kVitalItemNames.size() ? kVitalItemNames[vital_id] : "Vital Item";
}

::core::StrID MakeItemStackId(u32 category, u32 item_id) {
    const Str key = std::format("item.{}.{}", category, item_id);
    return ::core::StrID(key);
}

bool AddVitalItem(Inventory& inventory, u32 vital_id) {
    if (vital_id == 0u || HasVitalItem(inventory, vital_id)) return false;
    inventory.vital_items.push_back(vital_id);
    return true;
}

bool RemoveVitalItem(Inventory& inventory, u32 vital_id) noexcept {
    const auto it = std::ranges::find(inventory.vital_items, vital_id);
    if (it == inventory.vital_items.end()) return false;
    inventory.vital_items.erase(it);
    return true;
}

bool HasVitalItem(const Inventory& inventory, u32 vital_id) noexcept {
    return vital_id != 0u && std::ranges::find(inventory.vital_items, vital_id) != inventory.vital_items.end();
}

UniqueItemId EquippedGear::Find(core::StrID slot_id) const noexcept {
    for (const EquippedEntry& entry : slots) {
        if (entry.slot_id == slot_id) return entry.item_id;
    }
    return kInvalidUniqueItemId;
}

i64 AddStack(Inventory& inventory, core::StrID item_id, i64 quantity, i64 max_stack) {
    if (item_id.empty() || quantity <= 0) return 0;

    for (ItemStack& stack : inventory.stacks) {
        if (stack.item_id != item_id) continue;
        const i64 cap = max_stack > 0 ? max_stack : stack.max_stack;
        const i64 next = cap > 0 ? std::min(stack.quantity + quantity, cap) : (stack.quantity + quantity);
        const i64 added = next - stack.quantity;
        stack.quantity = next;
        return added;
    }

    const i64 added = max_stack > 0 ? std::min(quantity, max_stack) : quantity;
    inventory.stacks.push_back(ItemStack{item_id, added, max_stack});
    return added;
}

bool RemoveStack(Inventory& inventory, core::StrID item_id, i64 quantity) {
    if (item_id.empty() || quantity <= 0) return false;

    for (usize i = 0u; i < inventory.stacks.size(); ++i) {
        if (inventory.stacks[i].item_id != item_id) continue;
        if (inventory.stacks[i].quantity < quantity) return false;
        inventory.stacks[i].quantity -= quantity;
        if (inventory.stacks[i].quantity == 0) {
            inventory.stacks.erase(inventory.stacks.begin() + static_cast<isize>(i));
        }
        return true;
    }
    return false;
}

i64 StackCount(const Inventory& inventory, core::StrID item_id) noexcept {
    for (const ItemStack& stack : inventory.stacks) {
        if (stack.item_id == item_id) return stack.quantity;
    }
    return 0;
}

UniqueItemId CreateUniqueItem(Inventory& inventory, const UniqueItem& spec) {
    const UniqueItemId item_id = inventory.unique_items.Insert(spec);
    inventory.carried_unique_items.push_back(item_id);
    return item_id;
}

bool EquipUniqueItem(EquippedGear& gear, StatModifierList& mods, bool& dirty_stats, Inventory& inventory,
                     core::StrID slot_id, UniqueItemId item_id) {
    if (slot_id.empty() || !item_id.Valid() || !inventory.ContainsUnique(item_id)) return false;
    if (!EraseCarriedUniqueItem(inventory, item_id)) return false;

    (void)UnequipSlot(gear, mods, dirty_stats, inventory, slot_id);

    bool updated = false;
    for (EquippedEntry& entry : gear.slots) {
        if (entry.slot_id == slot_id) {
            entry.item_id = item_id;
            updated = true;
            break;
        }
    }
    if (!updated) {
        gear.slots.push_back(EquippedEntry{slot_id, item_id});
    }
    dirty_stats = true;
    return true;
}

Opt<UniqueItemId> UnequipSlot(EquippedGear& gear, StatModifierList& mods, bool& dirty_stats, Inventory& inventory,
                              core::StrID slot_id) {
    if (slot_id.empty()) return std::nullopt;

    for (usize i = 0u; i < gear.slots.size(); ++i) {
        if (gear.slots[i].slot_id != slot_id) continue;
        const UniqueItemId removed = gear.slots[i].item_id;
        gear.slots.erase(gear.slots.begin() + static_cast<isize>(i));
        (void)DetachModifiersBySource(mods, dirty_stats, slot_id);
        if (removed.Valid() && inventory.ContainsUnique(removed)) {
            inventory.carried_unique_items.push_back(removed);
            return removed;
        }
        return std::nullopt;
    }
    return std::nullopt;
}

} // namespace bof3::party
