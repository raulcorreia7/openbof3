#include <bof3/systems/inventory.hpp>

#include <algorithm>

namespace bof3::systems {

namespace {

bool erase_unique_item(Inventory& inventory, entt::entity item_entity) noexcept {
    for (usize i = 0u; i < inventory.unique_items.size(); ++i) {
        if (inventory.unique_items[i] == item_entity) {
            inventory.unique_items.erase(inventory.unique_items.begin() + static_cast<isize>(i));
            return true;
        }
    }
    return false;
}

} // namespace

entt::entity EquippedGear::find(core::StrID slot_id) const noexcept {
    for (const EquippedEntry& entry : slots) {
        if (entry.slot_id == slot_id) return entry.item_entity;
    }
    return entt::null;
}

i64 add_stack(Inventory& inventory, core::StrID item_id, i64 quantity, i64 max_stack) {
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

bool remove_stack(Inventory& inventory, core::StrID item_id, i64 quantity) {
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

i64 stack_count(const Inventory& inventory, core::StrID item_id) noexcept {
    for (const ItemStack& stack : inventory.stacks) {
        if (stack.item_id == item_id) return stack.quantity;
    }
    return 0;
}

entt::entity create_unique_item(entt::registry& reg, Inventory& inventory, const UniqueItem& spec) {
    const entt::entity item_entity = reg.create();
    reg.emplace<UniqueItem>(item_entity, spec);
    inventory.unique_items.push_back(item_entity);
    return item_entity;
}

bool equip_unique_item(entt::registry& reg, entt::entity actor, Inventory& inventory, core::StrID slot_id,
                       entt::entity item_entity) {
    if (actor == entt::null || !reg.valid(actor) || slot_id.empty()) return false;
    if (item_entity == entt::null || !reg.valid(item_entity) || !reg.all_of<UniqueItem>(item_entity)) {
        return false;
    }
    if (!erase_unique_item(inventory, item_entity)) {
        return false;
    }

    (void)unequip_slot(reg, actor, inventory, slot_id);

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

    const auto& unique = reg.get<UniqueItem>(item_entity);
    for (const StatModifier& base_mod : unique.rolled_modifiers) {
        StatModifier mod = base_mod;
        mod.source_id = slot_id;
        attach_modifier(reg, actor, mod);
    }
    return true;
}

Opt<entt::entity> unequip_slot(entt::registry& reg, entt::entity actor, Inventory& inventory, core::StrID slot_id) {
    if (actor == entt::null || !reg.valid(actor) || slot_id.empty()) return std::nullopt;
    auto* gear = reg.try_get<EquippedGear>(actor);
    if (gear == nullptr) return std::nullopt;

    for (usize i = 0u; i < gear->slots.size(); ++i) {
        if (gear->slots[i].slot_id != slot_id) continue;
        const entt::entity removed = gear->slots[i].item_entity;
        gear->slots.erase(gear->slots.begin() + static_cast<isize>(i));
        detach_modifiers_by_source(reg, actor, slot_id);
        if (removed != entt::null && reg.valid(removed)) {
            inventory.unique_items.push_back(removed);
            return removed;
        }
        return std::nullopt;
    }
    return std::nullopt;
}

} // namespace bof3::systems
