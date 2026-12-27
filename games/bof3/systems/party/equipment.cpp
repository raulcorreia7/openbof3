#include <bof3/systems/party/equipment.hpp>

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
    const Item* candidate = catalog.FindItem(item_id);
    if (candidate == nullptr) return out;

    out.slot_matches = ItemMatchesSlot(*candidate, slot);
    out.eligible = CanEquipItem(*candidate, slot, character_class_bit);

    const u32 current_id = loadout.Get(slot);
    const Item* current = current_id != kEmptyEquipItemId ? catalog.FindItem(current_id) : nullptr;
    const i32 old_pwr = current != nullptr ? current->pwr : 0;
    const i32 old_def = current != nullptr ? current->def : 0;
    const i32 old_agl = current != nullptr ? current->agl : 0;
    const i32 old_int = current != nullptr ? current->intl : 0;

    out.delta = EquipStatBonus{
        .power = candidate->pwr - old_pwr,
        .defense = candidate->def - old_def,
        .agility = candidate->agl - old_agl,
        .intelligence = candidate->intl - old_int,
    };
    return out;
}

Opt<u32> EquipItem(sim::EntityStore& reg, sim::Entity member, const core::CatalogView& catalog, EquipSlot slot,
                   u32 item_id, u32 character_class_bit) {
    if (member == sim::kNullEntity || !reg.valid(member) || slot == EquipSlot::Count) return {};
    const Item* candidate = catalog.FindItem(item_id);
    if (candidate == nullptr || !CanEquipItem(*candidate, slot, character_class_bit)) return {};

    auto& loadout = reg.get_or_emplace<EquipmentLoadout>(member);
    const u32 previous = loadout.Get(slot);
    loadout.Set(slot, item_id);
    return previous;
}

u32 UnequipItem(sim::EntityStore& reg, sim::Entity member, EquipSlot slot) {
    if (member == sim::kNullEntity || !reg.valid(member) || slot == EquipSlot::Count) return kEmptyEquipItemId;
    auto* loadout = reg.try_get<EquipmentLoadout>(member);
    if (loadout == nullptr) return kEmptyEquipItemId;
    const u32 previous = loadout->Get(slot);
    loadout->Set(slot, kEmptyEquipItemId);
    return previous;
}

EquipStatBonus ComputeEquipTotals(const core::CatalogView& catalog, const EquipmentLoadout& loadout) noexcept {
    EquipStatBonus total{};
    for (usize i = 0u; i < kRetailEquipSlotCount; ++i) {
        const u32 item_id = loadout.slots[i];
        if (item_id == kEmptyEquipItemId) continue;
        if (const Item* item = catalog.FindItem(item_id)) {
            total.power += item->pwr;
            total.defense += item->def;
            total.agility += item->agl;
            total.intelligence += item->intl;
        }
    }
    return total;
}

} // namespace bof3::party
