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
constexpr u32 kCategoryConsumable = 0u;
constexpr u32 kCategoryWeapon = 1u;
constexpr u32 kCategoryArmor = 2u;
constexpr u32 kCategoryAccessory = 3u;

constexpr core::StrID kSkillInkKey = "item.skill_ink"_id;

[[nodiscard]] const Item* FindItemByProto(const GameContent* content, core::StrID proto_id) noexcept {
    if (content == nullptr) return nullptr;
    for (const Item& it : content->items) {
        if (core::StrID(it.name) == proto_id) return &it;
    }
    return nullptr;
}

[[nodiscard]] bool ItemMatchesEquipSlot(const Item& item, EquipSlot slot) noexcept {
    if (item.category == kCategoryConsumable) return false;
    if (item.slot == 0u) {
        if (item.category == kCategoryWeapon) return slot == EquipSlot::Weapon;
        if (item.category == kCategoryArmor) return slot == EquipSlot::Armor;
        if (item.category == kCategoryAccessory) return slot == EquipSlot::Acc1 || slot == EquipSlot::Acc2;
        return false;
    }
    if (slot == EquipSlot::Acc1 || slot == EquipSlot::Acc2) {
        return item.slot == static_cast<u32>(EquipSlot::Acc1) || item.slot == static_cast<u32>(EquipSlot::Acc2);
    }
    return item.slot == static_cast<u32>(slot);
}

[[nodiscard]] u32 MemberCharBit(const entt::registry& reg, entt::entity member) noexcept {
    constexpr u32 kMaxCharBitShift = 32u;
    if (const auto* id = reg.try_get<CharacterIdentity>(member); id != nullptr && id->character_id < kMaxCharBitShift) {
        return 1u << id->character_id;
    }
    return 0u;
}

[[nodiscard]] entt::entity FindSkillRecipient(const entt::registry& reg, const party::PartyRoster* roster,
                                              entt::entity donor, u32 skill_id) noexcept {
    if (roster == nullptr) return entt::null;
    entt::entity fallback = entt::null;
    for (const entt::entity candidate : roster->active_members) {
        if (candidate == donor || !reg.valid(candidate)) continue;
        const auto* book = reg.try_get<SkillNoteBook>(candidate);
        if (book == nullptr || !book->HasSkill(skill_id)) return candidate;
        if (fallback == entt::null) fallback = candidate;
    }
    return fallback;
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

StrView CampMenu::FormationName(battle::FormationId formation) noexcept {
    switch (formation) {
    case battle::FormationId::Normal:
        return "Normal";
    case battle::FormationId::Attack:
        return "Attack";
    case battle::FormationId::Defense:
        return "Defense";
    case battle::FormationId::Chain:
        return "Chain";
    case battle::FormationId::Magic:
        return "Magic";
    case battle::FormationId::Refuge:
        return "Refuge";
    }
    return "Normal";
}

const Item* CampMenu::FindItemByStackId(const GameContent* content, core::StrID stack_id) {
    if (content == nullptr) return nullptr;
    for (const Item& it : content->items) {
        if (core::StrID(it.name) == stack_id) return &it;
        const Str key = std::format("item.{}.{}", it.category, it.id);
        if (core::StrID(key) == stack_id) return &it;
    }
    return nullptr;
}

const Item* CampMenu::FindFirstEquipCandidate(const entt::registry& reg, entt::entity member,
                                              const party::Inventory& inventory, const GameContent* content,
                                              EquipSlot slot) {
    if (content == nullptr || member == entt::null || !reg.valid(member)) return nullptr;
    const u32 char_bit = MemberCharBit(reg, member);
    for (const auto& stack : inventory.stacks) {
        if (stack.quantity <= 0) continue;
        const Item* item = FindItemByStackId(content, stack.item_id);
        if (item == nullptr || !ItemMatchesEquipSlot(*item, slot)) continue;
        if (!IsItemEligible(*item, char_bit)) continue;
        return item;
    }
    return nullptr;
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
    if (const auto* gear = reg.try_get<party::EquippedGear>(member)) {
        const entt::entity cur = gear->find(EquipSlotId(slot));
        if (cur != entt::null && reg.valid(cur)) {
            if (const auto* u = reg.try_get<party::UniqueItem>(cur)) {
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

bool CampMenu::EquipItem(entt::registry& reg, entt::entity member, party::Inventory& inventory, const Item& item,
                         EquipSlot slot, u32 char_bit) {
    if (member == entt::null || !reg.valid(member)) return false;
    if (!IsItemEligible(item, char_bit)) return false;

    const core::StrID slot_id = EquipSlotId(slot);
    (void)party::UnequipSlot(reg, member, inventory, slot_id);

    const entt::entity item_ent = party::CreateUniqueItem(reg, inventory,
                                                          party::UniqueItem{
                                                              .prototype_id = core::StrID(item.name),
                                                              .display_name = item.name,
                                                              .item_level = 1,
                                                          });
    const auto add_mod = [&](party::StatKind stat, i32 val) {
        if (val != 0) {
            party::AttachModifier(reg, item_ent,
                                  party::StatModifier{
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

    return party::EquipUniqueItem(reg, member, inventory, slot_id, item_ent);
}

bool CampMenu::UnequipItem(entt::registry& reg, entt::entity member, party::Inventory& inventory, EquipSlot slot) {
    if (member == entt::null || !reg.valid(member)) return false;
    return party::UnequipSlot(reg, member, inventory, EquipSlotId(slot)).has_value();
}

namespace {

i64 ApplyFieldCure(entt::registry& reg, entt::entity target, i64 heal_power) noexcept {
    if (target == entt::null || !reg.valid(target)) return 0;
    auto* tv = reg.try_get<party::Vitals>(target);
    if (tv == nullptr) return 0;
    const auto* stats = reg.try_get<party::ResolvedAttributes>(target);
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
    auto* caster_vitals = bindings.registry->try_get<party::Vitals>(caster);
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

bool CampMenu::TransferSkillNote(entt::registry& reg, party::Inventory& inventory, entt::entity donor,
                                 entt::entity recipient, u32 skill_id, bool free_skill_notes) {
    if (donor == entt::null || recipient == entt::null || donor == recipient) return false;
    if (!reg.valid(donor) || !reg.valid(recipient)) return false;
    auto* donor_book = reg.try_get<SkillNoteBook>(donor);
    if (donor_book == nullptr || !donor_book->HasSkill(skill_id)) return false;
    auto& dest_book = reg.get_or_emplace<SkillNoteBook>(recipient);
    if (dest_book.HasSkill(skill_id)) return false;

    if (!free_skill_notes) {
        if (!party::RemoveStack(inventory, kSkillInkKey, 1)) return false;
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
    if (m_row >= count) m_row = count - 1u;
    if ((repeated & openbof::kInputUp) != 0u) m_row = (m_row + count - 1u) % count;
    if ((repeated & openbof::kInputDown) != 0u) m_row = (m_row + 1u) % count;
    if ((pressed & openbof::kInputConfirm) == 0u || m_row >= count) return;

    const entt::entity member = ActiveMember(bindings);
    if (member == entt::null || bindings.registry == nullptr || !bindings.registry->valid(member)) return;

    const core::StrID item_id = bindings.inventory->stacks[m_row].item_id;
    const Item* item = FindItemByStackId(bindings.content, item_id);
    if (item != nullptr && item->category != kCategoryConsumable) {
        m_status = "Cannot use here.";
        return;
    }
    if (!party::RemoveStack(*bindings.inventory, item_id, 1)) return;

    const i64 heal = (item != nullptr && item->magnitude > 0u) ? static_cast<i64>(item->magnitude) : kDefaultItemHeal;
    if (auto* v = bindings.registry->try_get<party::Vitals>(member)) {
        const auto* r = bindings.registry->try_get<party::ResolvedAttributes>(member);
        const i64 max_hp = r != nullptr ? r->max_hp : v->hp + heal;
        v->hp = std::min(max_hp, v->hp + heal);
    }
    m_status = item != nullptr ? std::format("Used {}.", item->name) : Str{"Used item."};
    if (!bindings.inventory->stacks.empty() && m_row >= bindings.inventory->stacks.size()) {
        m_row = bindings.inventory->stacks.size() - 1u;
    }
}

void CampMenu::TickEquip(u32 repeated, u32 pressed, CampMenuBindings& bindings) {
    auto slot_idx = static_cast<usize>(m_equip_slot);
    if ((repeated & openbof::kInputUp) != 0u)
        slot_idx = (slot_idx + kRetailEquipSlotCount - 1u) % kRetailEquipSlotCount;
    if ((repeated & openbof::kInputDown) != 0u) slot_idx = (slot_idx + 1u) % kRetailEquipSlotCount;
    m_equip_slot = static_cast<EquipSlot>(slot_idx);
    if ((pressed & openbof::kInputCancel) != 0u) return;
    if (bindings.registry == nullptr || bindings.inventory == nullptr) return;
    const entt::entity member = ActiveMember(bindings);
    if (member == entt::null || !bindings.registry->valid(member)) return;

    if ((pressed & openbof::kInputConfirm) != 0u && bindings.content != nullptr) {
        const u32 char_bit = MemberCharBit(*bindings.registry, member);
        const Item* candidate = nullptr;
        core::StrID stack_id{};
        for (const auto& stack : bindings.inventory->stacks) {
            if (stack.quantity <= 0) continue;
            const Item* item = FindItemByStackId(bindings.content, stack.item_id);
            if (item == nullptr || !ItemMatchesEquipSlot(*item, m_equip_slot)) continue;
            if (!IsItemEligible(*item, char_bit)) continue;
            candidate = item;
            stack_id = stack.item_id;
            break;
        }
        if (candidate != nullptr && party::RemoveStack(*bindings.inventory, stack_id, 1) &&
            EquipItem(*bindings.registry, member, *bindings.inventory, *candidate, m_equip_slot, char_bit)) {
            m_status = std::format("Equipped {}.", candidate->name);
        } else {
            m_status = "No gear for slot.";
        }
        return;
    }

    if ((pressed & openbof::kInputMenu) != 0u) {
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
        m_status = std::format("Formation set to {}.", FormationName(m_formation));
        (void)bindings;
    }
}

void CampMenu::TickSkill(u32 repeated, u32 pressed, CampMenuBindings& bindings) {
    if (bindings.registry == nullptr) return;
    const entt::entity donor = ActiveMember(bindings);
    if (donor == entt::null || !bindings.registry->valid(donor)) return;
    const auto* book = bindings.registry->try_get<SkillNoteBook>(donor);
    if (book == nullptr || book->skill_ids.empty()) {
        m_row = 0u;
        return;
    }

    const usize count = book->skill_ids.size();
    if (m_row >= count) m_row = count - 1u;
    if ((repeated & openbof::kInputUp) != 0u) m_row = (m_row + count - 1u) % count;
    if ((repeated & openbof::kInputDown) != 0u) m_row = (m_row + 1u) % count;
    if ((pressed & openbof::kInputConfirm) == 0u) return;

    const u32 skill_id = book->skill_ids[m_row];
    const entt::entity recipient = FindSkillRecipient(*bindings.registry, bindings.roster, donor, skill_id);
    if (recipient == entt::null || bindings.inventory == nullptr) {
        m_status = "Need Skill Ink or recipient.";
        return;
    }
    if (const auto* dest = bindings.registry->try_get<SkillNoteBook>(recipient);
        dest != nullptr && dest->HasSkill(skill_id)) {
        m_status = "Already learned.";
        return;
    }
    if (TransferSkillNote(*bindings.registry, *bindings.inventory, donor, recipient, skill_id,
                          bindings.free_skill_notes)) {
        m_status = "Skill transferred.";
    } else {
        m_status = "Need Skill Ink or recipient.";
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

void StepStatusMemberCursor(u32 repeated, const party::PartyRoster* roster, usize& member_index) noexcept {
    if (roster == nullptr || roster->active_members.empty()) return;
    const usize n = roster->active_members.size();
    if ((repeated & openbof::kInputUp) != 0u) member_index = (member_index + n - 1u) % n;
    if ((repeated & openbof::kInputDown) != 0u) member_index = (member_index + 1u) % n;
}

} // namespace

CampMenuResult CampMenu::Tick(u32 repeated, u32 pressed, CampMenuBindings& bindings) {
    m_last_sfx = CampMenuSfx::None;
    if (!m_open) return CampMenuResult::Closed;
    if ((pressed & openbof::kInputCancel) != 0u) {
        m_open = false;
        m_last_sfx = CampMenuSfx::Cancel;
        return CampMenuResult::Closed;
    }

    if (bindings.roster != nullptr && !bindings.roster->active_members.empty() &&
        (pressed & (openbof::kInputPrevious | openbof::kInputNext)) != 0u) {
        const usize n = bindings.roster->active_members.size();
        const usize delta = (pressed & openbof::kInputPrevious) != 0u ? (n - 1u) : 1u;
        m_member_index = (m_member_index + delta) % n;
        m_last_sfx = CampMenuSfx::Cursor;
        return CampMenuResult::Active;
    }

    constexpr auto kTabCount = static_cast<usize>(CampMenuTab::Count);
    if ((pressed & (openbof::kInputLeft | openbof::kInputRight)) != 0u) {
        const usize delta = (pressed & openbof::kInputLeft) != 0u ? (kTabCount - 1u) : 1u;
        m_tab = static_cast<CampMenuTab>((static_cast<usize>(m_tab) + delta) % kTabCount);
        m_row = 0u;
        m_last_sfx = CampMenuSfx::Cursor;
        return CampMenuResult::Active;
    }

    if ((repeated & (openbof::kInputUp | openbof::kInputDown)) != 0u) {
        m_last_sfx = CampMenuSfx::Cursor;
    } else if ((pressed & openbof::kInputConfirm) != 0u) {
        m_last_sfx = CampMenuSfx::Confirm;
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
