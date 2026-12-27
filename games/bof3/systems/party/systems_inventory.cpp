#include <bof3/systems/party/inventory.hpp>

#include <algorithm>

namespace bof3::party {

namespace {

bool EraseUniqueItem(Inventory& inventory, sim::Entity item_entity) noexcept {
    for (usize i = 0u; i < inventory.unique_items.size(); ++i) {
        if (inventory.unique_items[i] == item_entity) {
            inventory.unique_items.erase(inventory.unique_items.begin() + static_cast<isize>(i));
            return true;
        }
    }
    return false;
}

} // namespace

sim::Entity EquippedGear::find(core::StrID slot_id) const noexcept {
    for (const EquippedEntry& entry : slots) {
        if (entry.slot_id == slot_id) return entry.item_entity;
    }
    return sim::kNullEntity;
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

sim::Entity CreateUniqueItem(sim::EntityStore& reg, Inventory& inventory, const UniqueItem& spec) {
    const sim::Entity item_entity = reg.create();
    reg.emplace<UniqueItem>(item_entity, spec);
    inventory.unique_items.push_back(item_entity);
    return item_entity;
}

bool EquipUniqueItem(sim::EntityStore& reg, sim::Entity actor, Inventory& inventory, core::StrID slot_id,
                     sim::Entity item_entity) {
    if (actor == sim::kNullEntity || !reg.valid(actor) || slot_id.empty()) return false;
    if (item_entity == sim::kNullEntity || !reg.valid(item_entity) || !reg.all_of<UniqueItem>(item_entity)) {
        return false;
    }
    if (!EraseUniqueItem(inventory, item_entity)) {
        return false;
    }

    (void)UnequipSlot(reg, actor, inventory, slot_id);

    auto& gear = reg.get_or_emplace<EquippedGear>(actor);
    bool updated = false;
    for (EquippedEntry& entry : gear.slots) {
        if (entry.slot_id == slot_id) {
            entry.item_entity = item_entity;
            updated = true;
            break;
        }
    }
    if (!updated) {
        gear.slots.push_back(EquippedEntry{slot_id, item_entity});
    }
    return true;
}

Opt<sim::Entity> UnequipSlot(sim::EntityStore& reg, sim::Entity actor, Inventory& inventory, core::StrID slot_id) {
    if (actor == sim::kNullEntity || !reg.valid(actor) || slot_id.empty()) return std::nullopt;
    auto* gear = reg.try_get<EquippedGear>(actor);
    if (gear == nullptr) return std::nullopt;

    for (usize i = 0u; i < gear->slots.size(); ++i) {
        if (gear->slots[i].slot_id != slot_id) continue;
        const sim::Entity removed = gear->slots[i].item_entity;
        gear->slots.erase(gear->slots.begin() + static_cast<isize>(i));
        DetachModifiersBySource(reg, actor, slot_id);
        if (removed != sim::kNullEntity && reg.valid(removed)) {
            inventory.unique_items.push_back(removed);
            return removed;
        }
        return std::nullopt;
    }
    return std::nullopt;
}

void SortInventory(Inventory& inventory, const sim::EntityStore* reg) {
    std::ranges::stable_sort(inventory.stacks, [](const ItemStack& a, const ItemStack& b) noexcept {
        return a.item_id.hash < b.item_id.hash;
    });
    if (reg != nullptr) {
        std::ranges::stable_sort(inventory.unique_items, [&](sim::Entity a, sim::Entity b) noexcept {
            const auto* ua = reg->try_get<UniqueItem>(a);
            const auto* ub = reg->try_get<UniqueItem>(b);
            if (ua == nullptr || ub == nullptr) return ua != nullptr;
            if (ua->display_name != ub->display_name) return ua->display_name < ub->display_name;
            return ua->prototype_id.hash < ub->prototype_id.hash;
        });
    }
}

} // namespace bof3::party
