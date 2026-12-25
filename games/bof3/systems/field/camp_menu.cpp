#include "camp_menu.hpp"

#include <algorithm>
#include <format>
#include <utility>

namespace bof3::menu {
using namespace core::literals;
namespace {

constexpr u32 kCureDefaultApCost = 3u;
constexpr i64 kCureDefaultHeal = 50;
constexpr u32 kWarpDefaultApCost = 8u;
constexpr u32 kEscapeDefaultApCost = 4u;
constexpr u8 kMaxWindowSkins = 4u;
constexpr u8 kMaxMessageSpeeds = 3u;
constexpr usize kConfigRowSkin = 0u;
constexpr usize kConfigRowSpeed = 1u;
constexpr usize kConfigRowStereo = 2u;
constexpr usize kConfigRowCursor = 3u;
constexpr usize kConfigRowVibration = 4u;
constexpr usize kConfigRowCount = 5u;
constexpr usize kFieldMagicRowCount = 3u;
constexpr i64 kDefaultItemHeal = 50;

constexpr core::StrID kSkillInkKey = "item.skill_ink"_id;

[[nodiscard]] const Item* FindItemByProto(const GameContent* content, core::StrID proto_id) noexcept {
    if (content == nullptr) return nullptr;
    for (const Item& it : content->items) {
        if (core::StrID(it.name) == proto_id) return &it;
    }
    return nullptr;
}

} // namespace

void CampMenu::Open(CampMenuTab initial_tab) noexcept {
    m_open = true;
    m_tab = initial_tab;
    m_row = 0u;
    m_status.clear();
    m_last_magic = {};
}

void CampMenu::SelectTab(CampMenuTab tab) noexcept {
    if (static_cast<u8>(tab) < static_cast<u8>(CampMenuTab::Count)) {
        m_tab = tab;
        m_row = 0u;
    }
}

core::StrID CampMenu::EquipSlotId(EquipSlot slot) noexcept {
    switch (slot) {
    case EquipSlot::Weapon:
        return "equip.weapon"_id;
    case EquipSlot::Shield:
        return "equip.shield"_id;
    case EquipSlot::Helm:
        return "equip.helm"_id;
    case EquipSlot::Armor:
        return "equip.armor"_id;
    case EquipSlot::Acc1:
        return "equip.acc1"_id;
    case EquipSlot::Acc2:
        return "equip.acc2"_id;
    }
    return "equip.weapon"_id;
}

StrView CampMenu::EquipSlotName(EquipSlot slot) noexcept {
    switch (slot) {
    case EquipSlot::Weapon:
        return "Weapon";
    case EquipSlot::Shield:
        return "Shield";
    case EquipSlot::Helm:
        return "Helm";
    case EquipSlot::Armor:
        return "Armor";
    case EquipSlot::Acc1:
        return "Accessory 1";
    case EquipSlot::Acc2:
        return "Accessory 2";
    }
    return "Weapon";
}

StrView CampMenu::TabName(CampMenuTab tab) noexcept {
    switch (tab) {
    case CampMenuTab::Item:
        return "Item";
    case CampMenuTab::Equip:
        return "Equip";
    case CampMenuTab::Magic:
        return "Magic";
    case CampMenuTab::Status:
        return "Status";
    case CampMenuTab::Formation:
        return "Form";
    case CampMenuTab::Skill:
        return "Skill";
    case CampMenuTab::Config:
        return "Config";
    case CampMenuTab::Count:
        break;
    }
    return "Item";
}

bool CampMenu::IsItemEligible(const Item& item, u32 char_bit) noexcept {
    if (item.eligible == 0u || char_bit == 0u) return true;
    return (item.eligible & char_bit) != 0u;
}

EquipStatDelta CampMenu::PreviewEquipDelta(const entt::registry& reg, entt::entity member, const Item& candidate,
                                           EquipSlot slot, const GameContent* content) noexcept {
    EquipStatDelta delta{
        .power = candidate.pwr,
        .defense = candidate.def,
        .agility = candidate.agl,
        .intelligence = candidate.intl,
        .eligible = true,
    };
    if (member == entt::null || !reg.valid(member)) return delta;
    if (const auto* gear = reg.try_get<systems::EquippedGear>(member)) {
        const entt::entity cur = gear->find(EquipSlotId(slot));
        if (cur != entt::null && reg.valid(cur)) {
            if (const auto* u = reg.try_get<systems::UniqueItem>(cur)) {
                if (const Item* old_item = FindItemByProto(content, u->prototype_id)) {
                    delta.power -= old_item->pwr;
                    delta.defense -= old_item->def;
                    delta.agility -= old_item->agl;
                    delta.intelligence -= old_item->intl;
                }
            }
        }
    }
    return delta;
}

bool CampMenu::EquipItem(entt::registry& reg, entt::entity member, systems::Inventory& inventory, const Item& item,
                         EquipSlot slot, u32 char_bit) {
    if (member == entt::null || !reg.valid(member)) return false;
    if (!IsItemEligible(item, char_bit)) return false;

    const core::StrID slot_id = EquipSlotId(slot);
    (void)systems::UnequipSlot(reg, member, inventory, slot_id);

    const entt::entity item_ent = systems::CreateUniqueItem(reg, inventory,
                                                            systems::UniqueItem{
                                                                .prototype_id = core::StrID(item.name),
                                                                .display_name = item.name,
                                                                .item_level = 1,
                                                            });
    const auto add_mod = [&](systems::StatKind stat, i32 val) {
        if (val != 0) {
            systems::AttachModifier(reg, item_ent,
                                    systems::StatModifier{
                                        .source_id = slot_id,
                                        .stat = stat,
                                        .op = systems::ModifierOp::Flat,
                                        .value = static_cast<f64>(val),
                                    });
        }
    };
    add_mod(systems::StatKind::Power, item.pwr);
    add_mod(systems::StatKind::Defense, item.def);
    add_mod(systems::StatKind::Agility, item.agl);
    add_mod(systems::StatKind::Intelligence, item.intl);

    return systems::EquipUniqueItem(reg, member, inventory, slot_id, item_ent);
}

bool CampMenu::UnequipItem(entt::registry& reg, entt::entity member, systems::Inventory& inventory, EquipSlot slot) {
    if (member == entt::null || !reg.valid(member)) return false;
    return systems::UnequipSlot(reg, member, inventory, EquipSlotId(slot)).has_value();
}

namespace {

i64 ApplyFieldCure(entt::registry& reg, entt::entity target, i64 heal_power) noexcept {
    if (target == entt::null || !reg.valid(target)) return 0;
    auto* tv = reg.try_get<systems::Vitals>(target);
    if (tv == nullptr) return 0;
    const auto* stats = reg.try_get<systems::ResolvedAttributes>(target);
    const i64 max_hp = stats != nullptr ? stats->max_hp : tv->hp + heal_power;
    const i64 before = tv->hp;
    tv->hp = std::min(max_hp, tv->hp + std::max<i64>(1, heal_power));
    return tv->hp - before;
}

} // namespace

FieldMagicRequest CampMenu::CastFieldMagic(FieldMagicKind kind, u32 ap_cost, i64 heal_power, entt::entity caster,
                                           entt::entity target, CampMenuBindings& bindings) {
    FieldMagicRequest req{};
    if (bindings.registry == nullptr || caster == entt::null || !bindings.registry->valid(caster)) return req;
    auto* caster_vitals = bindings.registry->try_get<systems::Vitals>(caster);
    if (caster_vitals != nullptr && std::cmp_less(caster_vitals->ap, ap_cost)) {
        m_status = "Not enough AP.";
        return req;
    }
    if (kind == FieldMagicKind::Escape && !bindings.in_dungeon) {
        m_status = "Escape only works inside dungeons.";
        return req;
    }

    if (caster_vitals != nullptr) caster_vitals->ap -= static_cast<i64>(ap_cost);
    req.kind = kind;
    req.caster = caster;
    req.target = target != entt::null ? target : caster;

    if (kind == FieldMagicKind::Cure) {
        req.amount_healed = ApplyFieldCure(*bindings.registry, req.target, heal_power);
        m_status = std::format("Restored {} HP.", req.amount_healed);
    } else if (kind == FieldMagicKind::Warp) {
        m_status = "Warping to destination.";
    } else if (kind == FieldMagicKind::Escape) {
        m_status = "Escaping from dungeon.";
    }

    m_last_magic = req;
    return req;
}

bool CampMenu::TransferSkillNote(entt::registry& reg, systems::Inventory& inventory, entt::entity donor,
                                 entt::entity recipient, u32 skill_id, bool free_skill_notes) {
    if (donor == entt::null || recipient == entt::null || donor == recipient) return false;
    if (!reg.valid(donor) || !reg.valid(recipient)) return false;
    auto* donor_book = reg.try_get<SkillNoteBook>(donor);
    if (donor_book == nullptr || !donor_book->HasSkill(skill_id)) return false;
    auto& dest_book = reg.get_or_emplace<SkillNoteBook>(recipient);
    if (dest_book.HasSkill(skill_id)) return false;

    if (!free_skill_notes) {
        if (!systems::RemoveStack(inventory, kSkillInkKey, 1)) return false;
    }
    return dest_book.AddSkill(skill_id);
}

entt::entity CampMenu::ActiveMember(const CampMenuBindings& bindings) const noexcept {
    if (bindings.roster == nullptr || bindings.roster->active_members.empty()) return entt::null;
    const usize idx = std::min(m_member_index, bindings.roster->active_members.size() - 1u);
    return bindings.roster->active_members[idx];
}

void CampMenu::TickItem(u32 repeated, u32 pressed, CampMenuBindings& bindings) {
    if (bindings.inventory == nullptr || bindings.inventory->stacks.empty()) return;
    const usize count = bindings.inventory->stacks.size();
    if ((repeated & openbof::kInputUp) != 0u) m_row = (m_row + count - 1u) % count;
    if ((repeated & openbof::kInputDown) != 0u) m_row = (m_row + 1u) % count;
    if ((pressed & openbof::kInputConfirm) != 0u && m_row < count) {
        const entt::entity member = ActiveMember(bindings);
        if (member != entt::null && bindings.registry != nullptr && bindings.registry->valid(member)) {
            const core::StrID item_id = bindings.inventory->stacks[m_row].item_id;
            if (systems::RemoveStack(*bindings.inventory, item_id, 1)) {
                if (auto* v = bindings.registry->try_get<systems::Vitals>(member)) {
                    const auto* r = bindings.registry->try_get<systems::ResolvedAttributes>(member);
                    const i64 max_hp = r != nullptr ? r->max_hp : v->hp + kDefaultItemHeal;
                    v->hp = std::min(max_hp, v->hp + kDefaultItemHeal);
                }
                m_status = "Used item.";
            }
        }
    }
}

void CampMenu::TickEquip(u32 repeated, u32 pressed, CampMenuBindings& bindings) {
    auto slot_idx = static_cast<usize>(m_equip_slot);
    if ((repeated & openbof::kInputUp) != 0u)
        slot_idx = (slot_idx + kRetailEquipSlotCount - 1u) % kRetailEquipSlotCount;
    if ((repeated & openbof::kInputDown) != 0u) slot_idx = (slot_idx + 1u) % kRetailEquipSlotCount;
    m_equip_slot = static_cast<EquipSlot>(slot_idx);
    if ((pressed & openbof::kInputCancel) != 0u) return;
    if ((pressed & openbof::kInputMenu) != 0u && bindings.registry != nullptr && bindings.inventory != nullptr) {
        const entt::entity member = ActiveMember(bindings);
        if (UnequipItem(*bindings.registry, member, *bindings.inventory, m_equip_slot)) {
            m_status = std::format("Unequipped {}.", EquipSlotName(m_equip_slot));
        }
    }
}

CampMenuResult CampMenu::TickMagic(u32 repeated, u32 pressed, CampMenuBindings& bindings) {
    if ((repeated & openbof::kInputUp) != 0u) m_row = (m_row + kFieldMagicRowCount - 1u) % kFieldMagicRowCount;
    if ((repeated & openbof::kInputDown) != 0u) m_row = (m_row + 1u) % kFieldMagicRowCount;
    if ((pressed & openbof::kInputConfirm) != 0u) {
        const entt::entity caster = ActiveMember(bindings);
        if (m_row == 0u) {
            (void)CastFieldMagic(FieldMagicKind::Cure, kCureDefaultApCost, kCureDefaultHeal, caster, caster, bindings);
        } else if (m_row == 1u) {
            const FieldMagicRequest r =
                CastFieldMagic(FieldMagicKind::Warp, kWarpDefaultApCost, 0, caster, caster, bindings);
            if (r.kind == FieldMagicKind::Warp) {
                m_open = false;
                return CampMenuResult::WarpRequested;
            }
        } else {
            const FieldMagicRequest r =
                CastFieldMagic(FieldMagicKind::Escape, kEscapeDefaultApCost, 0, caster, caster, bindings);
            if (r.kind == FieldMagicKind::Escape) {
                m_open = false;
                return CampMenuResult::EscapeRequested;
            }
        }
    }
    return CampMenuResult::Active;
}

void CampMenu::TickFormation(u32 repeated, u32 pressed, CampMenuBindings& bindings) {
    auto idx = static_cast<usize>(m_formation);
    if ((repeated & openbof::kInputUp) != 0u) idx = (idx + battle::kFormationCount - 1u) % battle::kFormationCount;
    if ((repeated & openbof::kInputDown) != 0u) idx = (idx + 1u) % battle::kFormationCount;
    m_formation = static_cast<battle::FormationId>(idx);
    if ((pressed & openbof::kInputConfirm) != 0u) {
        m_status = std::format("Formation set to {}.", static_cast<u32>(m_formation));
        (void)bindings;
    }
}

void CampMenu::TickSkill(u32 repeated, u32 pressed, CampMenuBindings& bindings) {
    (void)bindings;
    if ((repeated & openbof::kInputUp) != 0u && m_row > 0u) --m_row;
    if ((repeated & openbof::kInputDown) != 0u) ++m_row;
    if ((pressed & openbof::kInputConfirm) != 0u) {
        m_status = "Skill selected.";
    }
}

void CampMenu::TickConfig(u32 repeated, u32 pressed, CampMenuBindings& bindings) {
    if (bindings.config == nullptr) return;
    if ((repeated & openbof::kInputUp) != 0u) m_row = (m_row + kConfigRowCount - 1u) % kConfigRowCount;
    if ((repeated & openbof::kInputDown) != 0u) m_row = (m_row + 1u) % kConfigRowCount;
    const bool toggle = (pressed & (openbof::kInputConfirm | openbof::kInputLeft | openbof::kInputRight)) != 0u;
    if (!toggle) return;
    switch (m_row) {
    case kConfigRowSkin:
        bindings.config->window_skin = static_cast<u8>((bindings.config->window_skin + 1u) % kMaxWindowSkins);
        break;
    case kConfigRowSpeed:
        bindings.config->message_speed = static_cast<u8>((bindings.config->message_speed + 1u) % kMaxMessageSpeeds);
        break;
    case kConfigRowStereo:
        bindings.config->stereo = !bindings.config->stereo;
        break;
    case kConfigRowCursor:
        bindings.config->cursor_memory = !bindings.config->cursor_memory;
        break;
    case kConfigRowVibration:
        bindings.config->vibration = !bindings.config->vibration;
        break;
    default:
        break;
    }
}

namespace {

void StepStatusMemberCursor(u32 repeated, const systems::PartyRoster* roster, usize& member_index) noexcept {
    if (roster == nullptr || roster->active_members.empty()) return;
    const usize n = roster->active_members.size();
    if ((repeated & openbof::kInputUp) != 0u) member_index = (member_index + n - 1u) % n;
    if ((repeated & openbof::kInputDown) != 0u) member_index = (member_index + 1u) % n;
}

} // namespace

CampMenuResult CampMenu::Tick(u32 repeated, u32 pressed, CampMenuBindings& bindings) {
    if (!m_open) return CampMenuResult::Closed;
    if ((pressed & openbof::kInputCancel) != 0u) {
        m_open = false;
        return CampMenuResult::Closed;
    }

    constexpr auto kTabCount = static_cast<usize>(CampMenuTab::Count);
    if ((pressed & (openbof::kInputLeft | openbof::kInputRight)) != 0u) {
        const usize delta = (pressed & openbof::kInputLeft) != 0u ? (kTabCount - 1u) : 1u;
        m_tab = static_cast<CampMenuTab>((static_cast<usize>(m_tab) + delta) % kTabCount);
        m_row = 0u;
        return CampMenuResult::Active;
    }

    switch (m_tab) {
    case CampMenuTab::Item:
        TickItem(repeated, pressed, bindings);
        break;
    case CampMenuTab::Equip:
        TickEquip(repeated, pressed, bindings);
        break;
    case CampMenuTab::Magic:
        return TickMagic(repeated, pressed, bindings);
    case CampMenuTab::Status:
        StepStatusMemberCursor(repeated, bindings.roster, m_member_index);
        break;
    case CampMenuTab::Formation:
        TickFormation(repeated, pressed, bindings);
        break;
    case CampMenuTab::Skill:
        TickSkill(repeated, pressed, bindings);
        break;
    case CampMenuTab::Config:
        TickConfig(repeated, pressed, bindings);
        break;
    case CampMenuTab::Count:
        break;
    }
    return CampMenuResult::Active;
}

} // namespace bof3::menu
