#include "camp_menu.hpp"

#include <bof3/systems/core/rpg_formulas.hpp>
#include <bof3/systems/party/equipment.hpp>

#include <algorithm>
#include <format>
#include <utility>

namespace bof3::menu {
using namespace ::core::literals;
using ::core::StrID;
namespace {

constexpr u32 kCureDefaultApCost = 3u;
constexpr i64 kCureDefaultHeal = 50;
constexpr u32 kWarpDefaultApCost = 8u;
constexpr u32 kEscapeDefaultApCost = 4u;
constexpr u32 kPurifyDefaultApCost = 4u;
constexpr u32 kReviveDefaultApCost = 10u;
constexpr u8 kHolyNeutralRank = 5u;
constexpr i64 kMaxRetailInt = 65535;
constexpr u32 kMaxRetailSpellPower = 255u;
constexpr i64 kReviveHpDivisor = 2;
constexpr u8 kMaxWindowSkins = 4u;
constexpr u8 kMaxMessageSpeeds = 3u;
constexpr usize kConfigRowSkin = 0u;
constexpr usize kConfigRowSpeed = 1u;
constexpr usize kConfigRowStereo = 2u;
constexpr usize kConfigRowCursor = 3u;
constexpr usize kConfigRowVibration = 4u;
constexpr usize kConfigRowDevRoom = 5u;
constexpr usize kConfigRowCount = 5u;
constexpr usize kConfigRowCountWithDevRoom = 6u;
constexpr usize kFieldMagicRowCount = 5u;
constexpr usize kFieldMagicRowPurify = 3u;
constexpr usize kFieldMagicRowRevive = 4u;
constexpr i64 kDefaultItemHeal = 50;
constexpr u32 kCategoryConsumable = 0u;
constexpr u32 kCategoryWeapon = 1u;
constexpr u32 kCategoryArmor = 2u;
constexpr u32 kCategoryAccessory = 3u;

constexpr StrID kSkillInkKey = "item.skill_ink"_id;

[[nodiscard]] const Item* FindItemByProto(const GameContent* content, StrID proto_id) noexcept {
    if (content == nullptr) return nullptr;
    for (const Item& it : content->items) {
        if (StrID(it.name) == proto_id) return &it;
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
        return item.slot == std::to_underlying(EquipSlot::Acc1) || item.slot == std::to_underlying(EquipSlot::Acc2);
    }
    return item.slot == static_cast<u32>(slot);
}

[[nodiscard]] u32 MemberCharBit(const sim::EntityStore& reg, sim::Entity member) noexcept {
    constexpr u32 kMaxCharBitShift = 32u;
    if (const auto* id = reg.try_get<CharacterIdentity>(member); id != nullptr && id->character_id < kMaxCharBitShift) {
        return 1u << id->character_id;
    }
    return 0u;
}

[[nodiscard]] sim::Entity FindSkillRecipient(const sim::EntityStore& reg, const party::PartyRoster* roster,
                                             sim::Entity donor, u32 skill_id) noexcept {
    if (roster == nullptr) return sim::kNullEntity;
    sim::Entity fallback = sim::kNullEntity;
    for (const sim::Entity candidate : roster->active_members) {
        if (candidate == donor || !reg.valid(candidate)) continue;
        const auto* book = reg.try_get<SkillNoteBook>(candidate);
        if (book == nullptr || !book->HasSkill(skill_id)) return candidate;
        if (fallback == sim::kNullEntity) fallback = candidate;
    }
    return fallback;
}

} // namespace

void CampMenu::Open(CampMenuTab initial_tab) noexcept {
    m_open = true;
    m_tab = initial_tab;
    m_row = 0u;
    m_equip_picker_open = false;
    m_equip_picker_row = 0u;
    m_status.clear();
    m_last_magic = {};
}

void CampMenu::SelectTab(CampMenuTab tab) noexcept {
    if (static_cast<u8>(tab) < static_cast<u8>(CampMenuTab::Count)) {
        m_tab = tab;
        m_row = 0u;
        m_equip_picker_open = false;
        m_equip_picker_row = 0u;
    }
}

StrID CampMenu::EquipSlotId(EquipSlot slot) noexcept {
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

const Item* CampMenu::FindItemByStackId(const GameContent* content, StrID stack_id) {
    if (content == nullptr) return nullptr;
    for (const Item& it : content->items) {
        if (StrID(it.name) == stack_id) return &it;
        const Str key = std::format("item.{}.{}", it.category, it.id);
        if (StrID(key) == stack_id) return &it;
    }
    return nullptr;
}

std::vector<std::pair<const Item*, StrID>>
CampMenu::CollectEquipCandidates(const sim::EntityStore& reg, sim::Entity member, const party::Inventory& inventory,
                                 const GameContent* content, EquipSlot slot) {
    std::vector<std::pair<const Item*, StrID>> out{};
    if (content == nullptr || member == sim::kNullEntity || !reg.valid(member)) return out;
    const u32 char_bit = MemberCharBit(reg, member);
    for (const auto& stack : inventory.stacks) {
        if (stack.quantity <= 0) continue;
        const Item* item = FindItemByStackId(content, stack.item_id);
        if (item == nullptr || !ItemMatchesEquipSlot(*item, slot)) continue;
        if (!IsItemEligible(*item, char_bit)) continue;
        out.emplace_back(item, stack.item_id);
    }
    return out;
}

const Item* CampMenu::FindFirstEquipCandidate(const sim::EntityStore& reg, sim::Entity member,
                                              const party::Inventory& inventory, const GameContent* content,
                                              EquipSlot slot) {
    const auto candidates = CollectEquipCandidates(reg, member, inventory, content, slot);
    return candidates.empty() ? nullptr : candidates.front().first;
}

bool CampMenu::IsItemEligible(const Item& item, u32 char_bit) noexcept {
    if (item.eligible == 0u || char_bit == 0u) return true;
    return (item.eligible & char_bit) != 0u;
}

EquipStatDelta CampMenu::PreviewEquipDelta(const sim::EntityStore& reg, sim::Entity member, const Item& candidate,
                                           EquipSlot slot, const GameContent* content) noexcept {
    EquipStatDelta delta{
        .power = candidate.pwr,
        .defense = candidate.def,
        .agility = candidate.agl,
        .intelligence = candidate.intl,
        .eligible = true,
    };
    if (member == sim::kNullEntity || !reg.valid(member)) return delta;
    if (const auto* gear = reg.try_get<party::EquippedGear>(member)) {
        const sim::Entity cur = gear->find(EquipSlotId(slot));
        if (cur != sim::kNullEntity && reg.valid(cur)) {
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

namespace {

void ReturnUniqueToInventoryStack(const sim::EntityStore& reg, sim::Entity old_item, party::Inventory& inventory,
                                  const GameContent* content) {
    if (old_item == sim::kNullEntity || !reg.valid(old_item)) return;
    const auto* u = reg.try_get<party::UniqueItem>(old_item);
    if (u == nullptr) return;
    if (const Item* matched = FindItemByProto(content, u->prototype_id); matched != nullptr) {
        const StrID stack_key(std::format("item.{}.{}", matched->category, matched->id));
        (void)party::AddStack(inventory, stack_key, 1);
    } else if (u->prototype_id.hash != 0u) {
        (void)party::AddStack(inventory, u->prototype_id, 1);
    }
}

void SyncEquipmentLoadoutSlot(sim::EntityStore& reg, sim::Entity member, EquipSlot slot, u32 item_id) {
    auto& loadout = reg.get_or_emplace<party::EquipmentLoadout>(member);
    loadout.Set(static_cast<party::EquipSlot>(static_cast<u8>(slot)), item_id);
}

} // namespace

bool CampMenu::EquipItem(sim::EntityStore& reg, sim::Entity member, party::Inventory& inventory, const Item& item,
                         EquipSlot slot, u32 char_bit, const GameContent* content) {
    if (member == sim::kNullEntity || !reg.valid(member)) return false;
    if (!IsItemEligible(item, char_bit)) return false;

    const StrID slot_id = EquipSlotId(slot);
    if (const auto removed = party::UnequipSlot(reg, member, inventory, slot_id); removed.has_value()) {
        ReturnUniqueToInventoryStack(reg, *removed, inventory, content);
    }

    const sim::Entity item_ent = party::CreateUniqueItem(reg, inventory,
                                                         party::UniqueItem{
                                                             .prototype_id = StrID(item.name),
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

    const bool ok = party::EquipUniqueItem(reg, member, inventory, slot_id, item_ent);
    if (ok) SyncEquipmentLoadoutSlot(reg, member, slot, item.id);
    return ok;
}

bool CampMenu::UnequipItem(sim::EntityStore& reg, sim::Entity member, party::Inventory& inventory, EquipSlot slot,
                           const GameContent* content) {
    if (member == sim::kNullEntity || !reg.valid(member)) return false;
    const auto removed = party::UnequipSlot(reg, member, inventory, EquipSlotId(slot));
    if (!removed.has_value()) return false;
    ReturnUniqueToInventoryStack(reg, *removed, inventory, content);
    SyncEquipmentLoadoutSlot(reg, member, slot, party::kEmptyEquipItemId);
    return true;
}

namespace {

i64 ApplyFieldCure(sim::EntityStore& reg, sim::Entity target, i64 heal_power) noexcept {
    if (target == sim::kNullEntity || !reg.valid(target)) return 0;
    auto* tv = reg.try_get<party::Vitals>(target);
    if (tv == nullptr) return 0;
    const auto* stats = reg.try_get<party::ResolvedAttributes>(target);
    const i64 max_hp = stats != nullptr ? stats->max_hp : tv->hp + heal_power;
    const i64 before = tv->hp;
    tv->hp = std::min(max_hp, tv->hp + std::max<i64>(1, heal_power));
    return tv->hp - before;
}

} // namespace

FieldMagicRequest CampMenu::CastFieldMagic(FieldMagicKind kind, u32 ap_cost, i64 heal_power, sim::Entity caster,
                                           sim::Entity target, CampMenuBindings& bindings) {
    FieldMagicRequest req{};
    if (bindings.registry == nullptr || caster == sim::kNullEntity || !bindings.registry->valid(caster)) return req;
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
    req.target = target != sim::kNullEntity ? target : caster;

    if (kind == FieldMagicKind::Cure) {
        req.amount_healed = ApplyFieldCure(*bindings.registry, req.target, heal_power);
        m_status = std::format("Restored {} HP.", req.amount_healed);
    } else if (kind == FieldMagicKind::Purify) {
        if (auto* st = bindings.registry->try_get<StatusAilments>(req.target)) {
            st->mask = 0u;
        }
        m_status = "Cured status ailments.";
    } else if (kind == FieldMagicKind::Revive) {
        if (auto* tv = bindings.registry->try_get<party::Vitals>(req.target); tv != nullptr && tv->hp <= 0) {
            const auto* stats = bindings.registry->try_get<party::ResolvedAttributes>(req.target);
            const i64 max_hp = stats != nullptr ? stats->max_hp : std::max<i64>(2, heal_power);
            tv->hp = std::max<i64>(1, max_hp / kReviveHpDivisor);
            req.amount_healed = tv->hp;
            m_status = std::format("Revived with {} HP.", tv->hp);
        } else {
            m_status = "Target is already conscious.";
        }
    } else if (kind == FieldMagicKind::Warp) {
        m_status = "Warping to destination.";
    } else if (kind == FieldMagicKind::Escape) {
        m_status = "Escaping from dungeon.";
    }

    m_last_magic = req;
    return req;
}

bool CampMenu::TransferSkillNote(sim::EntityStore& reg, party::Inventory& inventory, sim::Entity donor,
                                 sim::Entity recipient, u32 skill_id, bool free_skill_notes) {
    if (donor == sim::kNullEntity || recipient == sim::kNullEntity || donor == recipient) return false;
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

sim::Entity CampMenu::ActiveMember(const CampMenuBindings& bindings) const noexcept {
    if (bindings.roster == nullptr || bindings.roster->active_members.empty()) return sim::kNullEntity;
    const usize idx = std::min(m_member_index, bindings.roster->active_members.size() - 1u);
    return bindings.roster->active_members[idx];
}

void CampMenu::TickItem(u32 repeated, u32 pressed, CampMenuBindings& bindings) {
    if (bindings.inventory == nullptr || bindings.inventory->stacks.empty()) return;
    const usize count = bindings.inventory->stacks.size();
    if (m_row >= count) m_row = count - 1u;
    if ((repeated & sdk::kInputUp) != 0u) m_row = (m_row + count - 1u) % count;
    if ((repeated & sdk::kInputDown) != 0u) m_row = (m_row + 1u) % count;
    if ((pressed & sdk::kInputConfirm) == 0u || m_row >= count) return;

    const sim::Entity member = ActiveMember(bindings);
    if (member == sim::kNullEntity || bindings.registry == nullptr || !bindings.registry->valid(member)) return;

    const StrID item_id = bindings.inventory->stacks[m_row].item_id;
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

namespace {

bool ApplyEquipCandidate(CampMenuBindings& bindings, sim::Entity member, EquipSlot slot, const Item& candidate,
                         StrID stack_id, Str& out_status) {
    const u32 char_bit = MemberCharBit(*bindings.registry, member);
    if (party::RemoveStack(*bindings.inventory, stack_id, 1) &&
        CampMenu::EquipItem(*bindings.registry, member, *bindings.inventory, candidate, slot, char_bit,
                            bindings.content)) {
        out_status = std::format("Equipped {}.", candidate.name);
        return true;
    }
    return false;
}

void TickEquipPicker(CampMenuBindings& bindings, sim::Entity member, EquipSlot slot, u32 repeated, u32 pressed,
                     bool& picker_open, usize& picker_row, Str& status) {
    const auto candidates =
        CampMenu::CollectEquipCandidates(*bindings.registry, member, *bindings.inventory, bindings.content, slot);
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

void CampMenu::TickEquip(u32 repeated, u32 pressed, CampMenuBindings& bindings) {
    if (bindings.registry == nullptr || bindings.inventory == nullptr) return;
    const sim::Entity member = ActiveMember(bindings);
    if (member == sim::kNullEntity || !bindings.registry->valid(member)) return;

    if (m_equip_picker_open) {
        TickEquipPicker(bindings, member, m_equip_slot, repeated, pressed, m_equip_picker_open, m_equip_picker_row,
                        m_status);
        return;
    }

    auto slot_idx = static_cast<usize>(m_equip_slot);
    if ((repeated & sdk::kInputUp) != 0u) slot_idx = (slot_idx + kRetailEquipSlotCount - 1u) % kRetailEquipSlotCount;
    if ((repeated & sdk::kInputDown) != 0u) slot_idx = (slot_idx + 1u) % kRetailEquipSlotCount;
    m_equip_slot = static_cast<EquipSlot>(slot_idx);
    if ((pressed & sdk::kInputCancel) != 0u) return;

    if ((pressed & sdk::kInputConfirm) != 0u && bindings.content != nullptr) {
        const auto candidates =
            CollectEquipCandidates(*bindings.registry, member, *bindings.inventory, bindings.content, m_equip_slot);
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
        if (UnequipItem(*bindings.registry, member, *bindings.inventory, m_equip_slot, bindings.content)) {
            m_status = std::format("Unequipped {}.", EquipSlotName(m_equip_slot));
        }
    }
}

namespace {

[[nodiscard]] sim::Entity PickFieldHealTarget(const CampMenuBindings& bindings, sim::Entity caster,
                                              bool prefer_ko) noexcept {
    if (bindings.registry == nullptr || bindings.roster == nullptr) return caster;
    sim::Entity best = caster;
    f64 worst_ratio = 2.0;
    for (const sim::Entity m : bindings.roster->active_members) {
        if (m == sim::kNullEntity || !bindings.registry->valid(m)) continue;
        const auto* v = bindings.registry->try_get<party::Vitals>(m);
        if (v == nullptr) continue;
        if (prefer_ko && v->hp <= 0) return m;
        if (!prefer_ko && v->hp > 0) {
            const auto* r = bindings.registry->try_get<party::ResolvedAttributes>(m);
            const f64 max_hp = static_cast<f64>(std::max<i64>(1, r != nullptr ? r->max_hp : 1));
            const f64 ratio = static_cast<f64>(v->hp) / max_hp;
            if (ratio < worst_ratio) {
                worst_ratio = ratio;
                best = m;
            }
        }
    }
    return best;
}

[[nodiscard]] i64 ComputeFieldCurePower(const sim::EntityStore* reg, sim::Entity caster,
                                        const GameContent* content) noexcept {
    i64 caster_int = 0;
    if (reg != nullptr && caster != sim::kNullEntity && reg->valid(caster)) {
        if (const auto* r = reg->try_get<party::ResolvedAttributes>(caster)) {
            caster_int = std::max<i64>(0, r->intelligence);
        }
    }
    if (content != nullptr) {
        for (const auto& ab : content->abilities) {
            if (ab.name.find("Heal") != Str::npos || ab.name.find("Cure") != Str::npos) {
                if (ab.power > kMaxRetailSpellPower || caster_int > kMaxRetailInt) {
                    constexpr i64 kHealDivisor = 100;
                    const i64 pwr = std::max<i64>(1, static_cast<i64>(ab.power));
                    return std::max<i64>(1, (pwr * (caster_int + kHealDivisor)) / kHealDivisor);
                }
                const auto pwr = static_cast<u8>(std::max<u32>(1u, ab.power));
                return std::max<i64>(
                    1, std::abs(CalculateHealAmount(pwr, static_cast<u16>(caster_int), kHolyNeutralRank)));
            }
        }
    }
    return kCureDefaultHeal;
}

[[nodiscard]] sim::Entity PickFieldStatusTarget(const CampMenuBindings& bindings, sim::Entity caster) noexcept {
    if (bindings.registry == nullptr || bindings.roster == nullptr) return caster;
    for (const sim::Entity m : bindings.roster->active_members) {
        if (m == sim::kNullEntity || !bindings.registry->valid(m)) continue;
        if (const auto* st = bindings.registry->try_get<StatusAilments>(m); st != nullptr && st->mask != 0u) {
            return m;
        }
    }
    return caster;
}

} // namespace

CampMenuResult CampMenu::TickMagic(u32 repeated, u32 pressed, CampMenuBindings& bindings) {
    if ((repeated & sdk::kInputUp) != 0u) m_row = (m_row + kFieldMagicRowCount - 1u) % kFieldMagicRowCount;
    if ((repeated & sdk::kInputDown) != 0u) m_row = (m_row + 1u) % kFieldMagicRowCount;
    if ((pressed & sdk::kInputConfirm) != 0u) {
        const sim::Entity caster = ActiveMember(bindings);
        if (m_row == 0u) {
            const sim::Entity target = PickFieldHealTarget(bindings, caster, false);
            const i64 power = ComputeFieldCurePower(bindings.registry, caster, bindings.content);
            (void)CastFieldMagic(FieldMagicKind::Cure, kCureDefaultApCost, power, caster, target, bindings);
        } else if (m_row == 1u) {
            const FieldMagicRequest r =
                CastFieldMagic(FieldMagicKind::Warp, kWarpDefaultApCost, 0, caster, caster, bindings);
            if (r.kind == FieldMagicKind::Warp) {
                m_open = false;
                return CampMenuResult::WarpRequested;
            }
        } else if (m_row == 2u) {
            const FieldMagicRequest r =
                CastFieldMagic(FieldMagicKind::Escape, kEscapeDefaultApCost, 0, caster, caster, bindings);
            if (r.kind == FieldMagicKind::Escape) {
                m_open = false;
                return CampMenuResult::EscapeRequested;
            }
        } else if (m_row == kFieldMagicRowPurify) {
            const sim::Entity target = PickFieldStatusTarget(bindings, caster);
            (void)CastFieldMagic(FieldMagicKind::Purify, kPurifyDefaultApCost, 0, caster, target, bindings);
        } else if (m_row == kFieldMagicRowRevive) {
            const sim::Entity target = PickFieldHealTarget(bindings, caster, true);
            (void)CastFieldMagic(FieldMagicKind::Revive, kReviveDefaultApCost, 0, caster, target, bindings);
        }
    }
    return CampMenuResult::Active;
}

void CampMenu::TickFormation(u32 repeated, u32 pressed, CampMenuBindings& bindings) {
    auto idx = static_cast<usize>(m_formation);
    if ((repeated & sdk::kInputUp) != 0u) idx = (idx + battle::kFormationCount - 1u) % battle::kFormationCount;
    if ((repeated & sdk::kInputDown) != 0u) idx = (idx + 1u) % battle::kFormationCount;
    m_formation = static_cast<battle::FormationId>(idx);
    if ((pressed & sdk::kInputConfirm) != 0u) {
        m_status = std::format("Formation set to {}.", FormationName(m_formation));
        (void)bindings;
    }
}

void CampMenu::TickSkill(u32 repeated, u32 pressed, CampMenuBindings& bindings) {
    if (bindings.registry == nullptr) return;
    const sim::Entity donor = ActiveMember(bindings);
    if (donor == sim::kNullEntity || !bindings.registry->valid(donor)) return;
    const auto* book = bindings.registry->try_get<SkillNoteBook>(donor);
    if (book == nullptr || book->skill_ids.empty()) {
        m_row = 0u;
        return;
    }

    const usize count = book->skill_ids.size();
    if (m_row >= count) m_row = count - 1u;
    if ((repeated & sdk::kInputUp) != 0u) m_row = (m_row + count - 1u) % count;
    if ((repeated & sdk::kInputDown) != 0u) m_row = (m_row + 1u) % count;
    if ((pressed & sdk::kInputConfirm) == 0u) return;

    const u32 skill_id = book->skill_ids[m_row];
    const sim::Entity recipient = FindSkillRecipient(*bindings.registry, bindings.roster, donor, skill_id);
    if (recipient == sim::kNullEntity || bindings.inventory == nullptr) {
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

CampMenuResult CampMenu::TickConfig(u32 repeated, u32 pressed, CampMenuBindings& bindings) {
    if (bindings.config == nullptr) return CampMenuResult::Active;
    const usize row_count = bindings.allow_dev_room ? kConfigRowCountWithDevRoom : kConfigRowCount;
    if (m_row >= row_count) m_row = 0u;
    if ((repeated & sdk::kInputUp) != 0u) m_row = (m_row + row_count - 1u) % row_count;
    if ((repeated & sdk::kInputDown) != 0u) m_row = (m_row + 1u) % row_count;
    if (m_row == kConfigRowDevRoom && bindings.allow_dev_room) {
        if ((pressed & sdk::kInputConfirm) != 0u) {
            m_open = false;
            m_last_sfx = CampMenuSfx::Confirm;
            return CampMenuResult::EnterDevRoom;
        }
        return CampMenuResult::Active;
    }
    const bool toggle = (pressed & (sdk::kInputConfirm | sdk::kInputLeft | sdk::kInputRight)) != 0u;
    if (!toggle) return CampMenuResult::Active;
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
    return CampMenuResult::Active;
}

namespace {

void StepStatusMemberCursor(u32 repeated, const party::PartyRoster* roster, usize& member_index) noexcept {
    if (roster == nullptr || roster->active_members.empty()) return;
    const usize n = roster->active_members.size();
    if ((repeated & sdk::kInputUp) != 0u) member_index = (member_index + n - 1u) % n;
    if ((repeated & sdk::kInputDown) != 0u) member_index = (member_index + 1u) % n;
}

} // namespace

CampMenuResult CampMenu::Tick(u32 repeated, u32 pressed, CampMenuBindings& bindings) {
    m_last_sfx = CampMenuSfx::None;
    if (!m_open) return CampMenuResult::Closed;
    if ((pressed & sdk::kInputCancel) != 0u) {
        if (m_tab == CampMenuTab::Equip && m_equip_picker_open) {
            m_equip_picker_open = false;
            m_last_sfx = CampMenuSfx::Cancel;
            return CampMenuResult::Active;
        }
        m_open = false;
        m_last_sfx = CampMenuSfx::Cancel;
        return CampMenuResult::Closed;
    }

    if (bindings.roster != nullptr && !bindings.roster->active_members.empty() &&
        (pressed & (sdk::kInputPrevious | sdk::kInputNext)) != 0u) {
        const usize n = bindings.roster->active_members.size();
        const usize delta = (pressed & sdk::kInputPrevious) != 0u ? (n - 1u) : 1u;
        m_member_index = (m_member_index + delta) % n;
        m_last_sfx = CampMenuSfx::Cursor;
        return CampMenuResult::Active;
    }

    constexpr auto kTabCount = static_cast<usize>(CampMenuTab::Count);
    if ((pressed & (sdk::kInputLeft | sdk::kInputRight)) != 0u) {
        const usize delta = (pressed & sdk::kInputLeft) != 0u ? (kTabCount - 1u) : 1u;
        m_tab = static_cast<CampMenuTab>((static_cast<usize>(m_tab) + delta) % kTabCount);
        m_row = 0u;
        m_last_sfx = CampMenuSfx::Cursor;
        return CampMenuResult::Active;
    }

    if ((repeated & (sdk::kInputUp | sdk::kInputDown)) != 0u) {
        m_last_sfx = CampMenuSfx::Cursor;
    } else if ((pressed & sdk::kInputConfirm) != 0u) {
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
        return TickConfig(repeated, pressed, bindings);
    case CampMenuTab::Count:
        break;
    }
    return CampMenuResult::Active;
}

} // namespace bof3::menu
