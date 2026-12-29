#include <bof3/systems/party/equipment.hpp>

#include "camp_menu_internal.hpp"

#include <format>
#include <utility>

namespace bof3::menu {
using ::core::StrID;
namespace {

constexpr u32 kCategoryWeapon = 1u;
constexpr u32 kCategoryArmor = 2u;
constexpr u32 kCategoryAccessory = 3u;

[[nodiscard]] const Item* FindItemByProto(const GameContent* content, StrID proto_id) noexcept {
    if (content == nullptr) return nullptr;
    for (const Item& it : content->items) {
        if (StrID(it.name) == proto_id) return &it;
    }
    return nullptr;
}

[[nodiscard]] bool ItemMatchesEquipSlot(const Item& item, EquipSlot slot) noexcept {
    if (item.category == internal::kCategoryConsumable) return false;
    if (item.slot == 0u) {
        if (item.category == kCategoryWeapon) return slot == EquipSlot::Weapon;
        if (item.category == kCategoryArmor) return slot == EquipSlot::Armor;
        if (item.category == kCategoryAccessory) return slot == EquipSlot::Acc1 || slot == EquipSlot::Acc2;
        return false;
    }
    if (slot == EquipSlot::Acc1 || slot == EquipSlot::Acc2) {
        return item.slot == std::to_underlying(EquipSlot::Acc1) || item.slot == std::to_underlying(EquipSlot::Acc2);
    }
    return item.slot == static_cast<u32>(slot);
}

[[nodiscard]] const Item* FindItemById(const GameContent* content, u32 item_id) noexcept {
    if (content == nullptr || item_id == 0u) return nullptr;
    for (const Item& it : content->items) {
        if (it.id == item_id && it.category != internal::kCategoryConsumable) return &it;
    }
    return nullptr;
}

void EraseCarriedUnique(party::Inventory& inventory, UniqueItemId item_id) {
    for (usize i = 0u; i < inventory.carried_unique_items.size(); ++i) {
        if (inventory.carried_unique_items[i] == item_id) {
            inventory.carried_unique_items.erase(inventory.carried_unique_items.begin() + static_cast<isize>(i));
            break;
        }
    }
    (void)inventory.unique_items.Erase(item_id);
}

void ReturnUniqueToInventoryStack(UniqueItemId old_item, party::Inventory& inventory, const GameContent* content) {
    const auto* u = inventory.FindUnique(old_item);
    if (u == nullptr) return;
    const StrID proto_id = u->prototype_id;
    if (const Item* matched = FindItemByProto(content, proto_id); matched != nullptr) {
        const StrID stack_key(std::format("item.{}.{}", matched->category, matched->id));
        (void)party::AddStack(inventory, stack_key, 1);
    } else if (!proto_id.empty()) {
        (void)party::AddStack(inventory, proto_id, 1);
    }
    EraseCarriedUnique(inventory, old_item);
}

bool ApplyEquipCandidate(CampMenuBindings& bindings, CharacterId member, EquipSlot slot, const Item& candidate,
                         StrID stack_id, Str& out_status) {
    const u32 char_bit = internal::MemberCharBit(*bindings.roster, member);
    if (!bindings.roster->Contains(member) || !CampMenu::IsItemEligible(candidate, char_bit)) {
        return false;
    }
    if (!party::RemoveStack(*bindings.inventory, stack_id, 1)) {
        return false;
    }
    if (CampMenu::EquipItem(*bindings.roster, member, *bindings.inventory, candidate, slot, char_bit,
                            bindings.content)) {
        out_status = std::format("Equipped {}.", candidate.name);
        return true;
    }
    (void)party::AddStack(*bindings.inventory, stack_id, 1);
    return false;
}

void TickEquipPicker(CampMenuBindings& bindings, CharacterId member, EquipSlot slot, u32 repeated, u32 pressed,
                     bool& picker_open, usize& picker_row, Str& status) {
    const auto candidates =
        CampMenu::CollectEquipCandidates(*bindings.roster, member, *bindings.inventory, bindings.content, slot);
    if (candidates.empty()) {
        picker_open = false;
        return;
    }
    const usize n = candidates.size();
    if (picker_row >= n) picker_row = n - 1u;
    if ((repeated & sdk::kInputUp) != 0u) picker_row = (picker_row + n - 1u) % n;
    if ((repeated & sdk::kInputDown) != 0u) picker_row = (picker_row + 1u) % n;
    if ((pressed & sdk::kInputConfirm) != 0u) {
        const auto& [cand, stack_id] = candidates[picker_row];
        (void)ApplyEquipCandidate(bindings, member, slot, *cand, stack_id, status);
        picker_open = false;
    }
}

} // namespace

std::vector<std::pair<const Item*, StrID>>
CampMenu::CollectEquipCandidates(const party::PartyRoster& roster, CharacterId member,
                                 const party::Inventory& inventory, const GameContent* content, EquipSlot slot) {
    std::vector<std::pair<const Item*, StrID>> out{};
    if (content == nullptr || !roster.Contains(member)) return out;
    const u32 char_bit = internal::MemberCharBit(roster, member);
    for (const auto& stack : inventory.stacks) {
        if (stack.quantity <= 0) continue;
        const Item* item = FindItemByStackId(content, stack.item_id);
        if (item == nullptr || !ItemMatchesEquipSlot(*item, slot)) continue;
        if (!IsItemEligible(*item, char_bit)) continue;
        out.emplace_back(item, stack.item_id);
    }
    return out;
}

const Item* CampMenu::FindFirstEquipCandidate(const party::PartyRoster& roster, CharacterId member,
                                              const party::Inventory& inventory, const GameContent* content,
                                              EquipSlot slot) {
    const auto candidates = CollectEquipCandidates(roster, member, inventory, content, slot);
    return candidates.empty() ? nullptr : candidates.front().first;
}

bool CampMenu::IsItemEligible(const Item& item, u32 char_bit) noexcept {
    if (item.eligible == 0u || char_bit == 0u) return true;
    return (item.eligible & char_bit) != 0u;
}

EquipStatDelta CampMenu::PreviewEquipDelta(const party::PartyRoster& roster, CharacterId member, const Item& candidate,
                                           EquipSlot slot, const GameContent* content,
                                           const party::Inventory* inventory) noexcept {
    EquipStatDelta delta{
        .power = candidate.pwr,
        .defense = candidate.def,
        .agility = candidate.agl,
        .intelligence = candidate.intl,
        .eligible = true,
    };
    const auto* ch = roster.Find(member);
    if (ch == nullptr) return delta;
    const Item* old_item = nullptr;
    if (inventory != nullptr) {
        const UniqueItemId cur = ch->unique_gear.Find(EquipSlotId(slot));
        if (const auto* u = inventory->FindUnique(cur)) {
            old_item = FindItemByProto(content, u->prototype_id);
        }
    }
    if (old_item == nullptr) {
        const u32 eq_id = ch->equipment.Get(static_cast<party::EquipSlot>(static_cast<u8>(slot)));
        old_item = FindItemById(content, eq_id);
    }
    if (old_item != nullptr) {
        delta.power -= old_item->pwr;
        delta.defense -= old_item->def;
        delta.agility -= old_item->agl;
        delta.intelligence -= old_item->intl;
    }
    return delta;
}

bool CampMenu::EquipItem(party::PartyRoster& roster, CharacterId member, party::Inventory& inventory, const Item& item,
                         EquipSlot slot, u32 char_bit, const GameContent* content) {
    auto* ch = roster.Find(member);
    if (ch == nullptr || !IsItemEligible(item, char_bit)) return false;

    const StrID slot_id = EquipSlotId(slot);
    if (const auto removed = party::UnequipSlot(*ch, inventory, slot_id); removed.has_value()) {
        ReturnUniqueToInventoryStack(*removed, inventory, content);
    }

    const UniqueItemId item_id = party::CreateUniqueItem(inventory, party::UniqueItem{
                                                                        .prototype_id = StrID(item.name),
                                                                        .display_name = item.name,
                                                                        .item_level = 1,
                                                                    });
    if (!party::EquipUniqueItem(*ch, inventory, slot_id, item_id)) {
        EraseCarriedUnique(inventory, item_id);
        return false;
    }
    const auto add_mod = [&](party::StatKind stat, i32 val) {
        if (val != 0) {
            party::AttachModifier(*ch, party::StatModifier{
                                           .source_id = slot_id,
                                           .stat = stat,
                                           .op = party::ModifierOp::Flat,
                                           .value = static_cast<f64>(val),
                                       });
        }
    };
    add_mod(party::StatKind::Power, item.pwr);
    add_mod(party::StatKind::Defense, item.def);
    add_mod(party::StatKind::Agility, item.agl);
    add_mod(party::StatKind::Intelligence, item.intl);
    ch->equipment.Set(static_cast<party::EquipSlot>(static_cast<u8>(slot)), item.id);
    return true;
}

bool CampMenu::UnequipItem(party::PartyRoster& roster, CharacterId member, party::Inventory& inventory, EquipSlot slot,
                           const GameContent* content) {
    auto* ch = roster.Find(member);
    if (ch == nullptr) return false;
    const auto removed = party::UnequipSlot(*ch, inventory, EquipSlotId(slot));
    if (!removed.has_value()) return false;
    ReturnUniqueToInventoryStack(*removed, inventory, content);
    ch->equipment.Set(static_cast<party::EquipSlot>(static_cast<u8>(slot)), party::kEmptyEquipItemId);
    return true;
}

void CampMenu::TickEquip(u32 repeated, u32 pressed, CampMenuBindings& bindings) {
    if (bindings.roster == nullptr || bindings.inventory == nullptr) return;
    const CharacterId member = ActiveMember(bindings);
    if (!bindings.roster->Contains(member)) return;

    if (m_equip_picker_open) {
        TickEquipPicker(bindings, member, m_equip_slot, repeated, pressed, m_equip_picker_open, m_equip_picker_row,
                        m_status);
        return;
    }

    if ((pressed & (sdk::kInputLeft | sdk::kInputRight)) != 0u && bindings.roster->active_members.size() >= 2u) {
        const usize n = bindings.roster->active_members.size();
        const usize delta = (pressed & sdk::kInputLeft) != 0u ? (n - 1u) : 1u;
        m_member_index = (m_member_index + delta) % n;
        ResetSubmenus();
        m_last_sfx = CampMenuSfx::Cursor;
        return;
    }

    auto slot_idx = static_cast<usize>(m_equip_slot);
    if ((repeated & sdk::kInputUp) != 0u) slot_idx = (slot_idx + kRetailEquipSlotCount - 1u) % kRetailEquipSlotCount;
    if ((repeated & sdk::kInputDown) != 0u) slot_idx = (slot_idx + 1u) % kRetailEquipSlotCount;
    m_equip_slot = static_cast<EquipSlot>(slot_idx);
    if ((pressed & sdk::kInputCancel) != 0u) return;

    if ((pressed & sdk::kInputConfirm) != 0u && bindings.content != nullptr) {
        const auto candidates =
            CollectEquipCandidates(*bindings.roster, member, *bindings.inventory, bindings.content, m_equip_slot);
        if (candidates.empty()) {
            m_status = "No gear for slot.";
            return;
        }
        if (candidates.size() >= 2u) {
            m_equip_picker_open = true;
            m_equip_picker_row = 0u;
            m_status = std::format("Select {} to equip.", EquipSlotName(m_equip_slot));
            return;
        }
        const auto& [candidate, stack_id] = candidates.front();
        if (!ApplyEquipCandidate(bindings, member, m_equip_slot, *candidate, stack_id, m_status)) {
            m_status = "No gear for slot.";
        }
        return;
    }

    if ((pressed & sdk::kInputMenu) != 0u) {
        if (UnequipItem(*bindings.roster, member, *bindings.inventory, m_equip_slot, bindings.content)) {
            m_status = std::format("Unequipped {}.", EquipSlotName(m_equip_slot));
        }
    }
}

} // namespace bof3::menu
