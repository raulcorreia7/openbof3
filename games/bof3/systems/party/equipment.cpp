#include <bof3/systems/party/equipment.hpp>
#include <bof3/systems/party/inventory.hpp>

#include <ankerl/unordered_dense.h>

namespace bof3::party {
namespace {

[[nodiscard]] bool ItemMatchesSlot(const Item& item, EquipSlot slot) noexcept {
    // Retail BOF3: Acc1 and Acc2 both accept accessory items (slot index 4 or 5).
    const auto target = static_cast<u32>(slot);
    if (slot == EquipSlot::Acc1 || slot == EquipSlot::Acc2) {
        return item.slot == std::to_underlying(EquipSlot::Acc1) || item.slot == std::to_underlying(EquipSlot::Acc2);
    }
    return item.slot == target;
}

} // namespace

bool CanEquipItem(const Item& item, EquipSlot slot, u32 character_class_bit) noexcept {
    if (!ItemMatchesSlot(item, slot)) return false;
    if (item.eligible == 0u || character_class_bit == 0u) return true;
    return (item.eligible & character_class_bit) != 0u;
}

EquipPreview PreviewEquip(const core::CatalogView& catalog, const EquipmentLoadout& loadout, EquipSlot slot,
                          u32 item_id, u32 character_class_bit) noexcept {
    EquipPreview out{};
    const auto candidate = catalog.ResolveItem(item_id);
    if (!candidate.has_value()) return out;

    out.slot_matches = ItemMatchesSlot(*candidate, slot);
    out.eligible = CanEquipItem(*candidate, slot, character_class_bit);

    const u32 current_id = loadout.Get(slot);
    const auto current = current_id != kEmptyEquipItemId ? catalog.ResolveItem(current_id) : Opt<Item>{};
    const i32 old_pwr = current.has_value() ? current->pwr : 0;
    const i32 old_def = current.has_value() ? current->def : 0;
    const i32 old_agl = current.has_value() ? current->agl : 0;
    const i32 old_int = current.has_value() ? current->intl : 0;

    out.delta = EquipStatBonus{
        .power = candidate->pwr - old_pwr,
        .defense = candidate->def - old_def,
        .agility = candidate->agl - old_agl,
        .intelligence = candidate->intl - old_int,
    };
    return out;
}

Opt<u32> EquipItem(EquipmentLoadout& loadout, const core::CatalogView& catalog, EquipSlot slot, u32 item_id,
                   u32 character_class_bit) {
    if (slot == EquipSlot::Count) return {};
    const auto candidate = catalog.ResolveItem(item_id);
    if (!candidate.has_value() || !CanEquipItem(*candidate, slot, character_class_bit)) return {};

    const u32 previous = loadout.Get(slot);
    loadout.Set(slot, item_id);
    return previous;
}

u32 UnequipItem(EquipmentLoadout& loadout, EquipSlot slot) noexcept {
    if (slot == EquipSlot::Count) return kEmptyEquipItemId;
    const u32 previous = loadout.Get(slot);
    loadout.Set(slot, kEmptyEquipItemId);
    return previous;
}

EquipStatBonus ComputeEquipTotals(const core::CatalogView& catalog, const EquipmentLoadout& loadout) noexcept {
    EquipStatBonus total{};
    for (usize i = 0u; i < kRetailEquipSlotCount; ++i) {
        const u32 item_id = loadout.slots[i];
        if (item_id == kEmptyEquipItemId) continue;
        if (const auto item = catalog.ResolveItem(item_id)) {
            total.power += item->pwr;
            total.defense += item->def;
            total.agility += item->agl;
            total.intelligence += item->intl;
        }
    }
    return total;
}

u32 CountDistinctCarriedWeapons(const Inventory& inventory, const GameContent* content) noexcept {
    if (content == nullptr) return 0u;
    ankerl::unordered_dense::set<u32> distinct{};
    for (const Item& item : content->items) {
        if (item.category != kCategoryWeapon) continue;
        const ::core::StrID key = MakeItemStackId(item.category, item.id);
        if (StackCount(inventory, key) > 0 || StackCount(inventory, ::core::StrID(item.name)) > 0) {
            distinct.insert(item.id);
        }
    }
    return static_cast<u32>(distinct.size());
}

} // namespace bof3::party
