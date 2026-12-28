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

[[nodiscard]] const Item* FindItemById(const GameContent* content, u32 item_id) noexcept {
    if (content == nullptr || item_id == 0u) return nullptr;
    for (const Item& it : content->items) {
        if (it.id == item_id && it.category != kCategoryConsumable) return &it;
    }
    return nullptr;
}

[[nodiscard]] u32 MemberCharBit(const party::PartyRoster& roster, CharacterId member) noexcept {
    constexpr u32 kMaxCharBitShift = 32u;
    if (const auto* ch = roster.Find(member); ch != nullptr && ch->identity.character_id < kMaxCharBitShift) {
        return 1u << ch->identity.character_id;
    }
    return 0u;
}

[[nodiscard]] CharacterId FindSkillRecipient(const party::PartyRoster& roster, CharacterId donor,
                                             u32 skill_id) noexcept {
    CharacterId fallback = kInvalidCharacterId;
    for (const CharacterId candidate : roster.active_members) {
        if (candidate == donor) continue;
        const auto* ch = roster.Find(candidate);
        if (ch == nullptr) continue;
        if (!ch->progression.HasAnySkill(skill_id)) return candidate;
        if (!fallback.Valid()) fallback = candidate;
    }
    return fallback;
}

} // namespace

void CampMenu::ResetSubmenus() noexcept {
    m_equip_picker_open = false;
    m_equip_picker_row = 0u;
    m_item_target_open = false;
    m_item_target_row = 0u;
}

void CampMenu::SyncMemoryFromBindings(const CampMenuBindings& bindings) noexcept {
    if (bindings.config == nullptr || !bindings.config->cursor_memory) return;
    if (bindings.cursor_memory != nullptr) {
        m_cursor_memory = *bindings.cursor_memory;
    }
}

void CampMenu::SyncMemoryToBindings(const CampMenuBindings& bindings) const noexcept {
    if (bindings.config == nullptr || !bindings.config->cursor_memory) return;
    if (bindings.cursor_memory != nullptr) {
        *bindings.cursor_memory = m_cursor_memory;
    }
}

void CampMenu::RestoreCursorMemory(const CampCursorMemory& memory) noexcept {
    m_cursor_memory = memory;
    constexpr usize kTabCount = static_cast<usize>(CampMenuTab::Count);
    m_tab = static_cast<CampMenuTab>(memory.last_tab < kTabCount ? memory.last_tab : 0u);
    m_member_index = memory.last_member;
    m_row = m_cursor_memory.tab_rows[static_cast<usize>(m_tab)];
    m_needs_memory_restore = false;
    ResetSubmenus();
}

void CampMenu::SwitchTab(CampMenuTab next_tab, const CampMenuBindings& bindings) noexcept {
    constexpr usize kTabCount = static_cast<usize>(CampMenuTab::Count);
    const auto prev_idx = static_cast<usize>(m_tab);
    const auto next_idx = static_cast<usize>(next_tab);
    if (next_idx >= kTabCount) return;
    const bool keep_cursor = bindings.config != nullptr && bindings.config->cursor_memory;
    if (keep_cursor) {
        m_cursor_memory.tab_rows[prev_idx] = m_row;
    }
    m_tab = next_tab;
    m_row = keep_cursor ? m_cursor_memory.tab_rows[next_idx] : 0u;
    if (keep_cursor) {
        m_cursor_memory.last_tab = next_idx;
        m_cursor_memory.last_member = m_member_index;
        SyncMemoryToBindings(bindings);
    }
    ResetSubmenus();
}

void CampMenu::Open(CampMenuTab initial_tab) noexcept {
    m_open = true;
    m_tab = initial_tab;
    m_row = 0u;
    m_needs_memory_restore = true;
    ResetSubmenus();
    m_status.clear();
    m_last_magic = {};
}

void CampMenu::SelectTab(CampMenuTab tab) noexcept {
    if (static_cast<u8>(tab) < static_cast<u8>(CampMenuTab::Count)) {
        m_tab = tab;
        m_row = 0u;
        m_needs_memory_restore = false;
        ResetSubmenus();
    }
}

void CampMenu::SelectMember(usize index) noexcept {
    if (m_member_index != index) {
        m_member_index = index;
        ResetSubmenus();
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
CampMenu::CollectEquipCandidates(const party::PartyRoster& roster, CharacterId member,
                                 const party::Inventory& inventory, const GameContent* content, EquipSlot slot) {
    std::vector<std::pair<const Item*, StrID>> out{};
    if (content == nullptr || !roster.Contains(member)) return out;
    const u32 char_bit = MemberCharBit(roster, member);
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

namespace {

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
    for (usize i = 0u; i < inventory.carried_unique_items.size(); ++i) {
        if (inventory.carried_unique_items[i] == old_item) {
            inventory.carried_unique_items.erase(inventory.carried_unique_items.begin() + static_cast<isize>(i));
            break;
        }
    }
    (void)inventory.unique_items.Erase(old_item);
}

} // namespace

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
    const bool ok = party::EquipUniqueItem(*ch, inventory, slot_id, item_id);
    if (!ok) {
        for (usize i = 0u; i < inventory.carried_unique_items.size(); ++i) {
            if (inventory.carried_unique_items[i] == item_id) {
                inventory.carried_unique_items.erase(inventory.carried_unique_items.begin() + static_cast<isize>(i));
                break;
            }
        }
        (void)inventory.unique_items.Erase(item_id);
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

namespace {

i64 ApplyFieldCure(party::PartyRoster& roster, CharacterId target, i64 heal_power) noexcept {
    auto* ch = roster.Find(target);
    if (ch == nullptr) return 0;
    const i64 max_hp = ch->stats.max_hp > 0 ? ch->stats.max_hp : ch->vitals.hp + heal_power;
    const i64 before = ch->vitals.hp;
    ch->vitals.hp = std::min(max_hp, ch->vitals.hp + std::max<i64>(1, heal_power));
    return ch->vitals.hp - before;
}

} // namespace

FieldMagicRequest CampMenu::CastFieldMagic(FieldMagicKind kind, u32 ap_cost, i64 heal_power, CharacterId caster,
                                           CharacterId target, CampMenuBindings& bindings) {
    FieldMagicRequest req{};
    if (bindings.roster == nullptr) return req;
    auto* caster_ch = bindings.roster->Find(caster);
    if (caster_ch == nullptr) return req;
    if (std::cmp_less(caster_ch->vitals.ap, ap_cost)) {
        m_status = "Not enough AP.";
        return req;
    }
    if (kind == FieldMagicKind::Escape && !bindings.in_dungeon) {
        m_status = "Escape only works inside dungeons.";
        return req;
    }

    caster_ch->vitals.ap -= static_cast<i64>(ap_cost);
    req.kind = kind;
    req.caster = caster;
    req.target = target.Valid() ? target : caster;

    if (kind == FieldMagicKind::Cure) {
        req.amount_healed = ApplyFieldCure(*bindings.roster, req.target, heal_power);
        m_status = std::format("Restored {} HP.", req.amount_healed);
    } else if (kind == FieldMagicKind::Purify) {
        if (auto* target_ch = bindings.roster->Find(req.target)) {
            target_ch->ailments.mask = 0u;
            target_ch->condition.status_mask = party::kStatusNone;
        }
        m_status = "Cured status ailments.";
    } else if (kind == FieldMagicKind::Revive) {
        if (auto* target_ch = bindings.roster->Find(req.target); target_ch != nullptr && target_ch->vitals.hp <= 0) {
            const i64 max_hp = target_ch->stats.max_hp > 0 ? target_ch->stats.max_hp : std::max<i64>(2, heal_power);
            target_ch->vitals.hp = std::max<i64>(1, max_hp / kReviveHpDivisor);
            req.amount_healed = target_ch->vitals.hp;
            m_status = std::format("Revived with {} HP.", target_ch->vitals.hp);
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

bool CampMenu::TransferSkillNote(party::PartyRoster& roster, party::Inventory& inventory, CharacterId donor,
                                 CharacterId recipient, u32 skill_id, bool free_skill_notes) {
    if (!donor.Valid() || !recipient.Valid() || donor == recipient) return false;
    const auto* donor_ch = roster.Find(donor);
    auto* recipient_ch = roster.Find(recipient);
    if (donor_ch == nullptr || recipient_ch == nullptr) return false;
    if (!donor_ch->progression.HasAnySkill(skill_id) || recipient_ch->progression.HasAnySkill(skill_id)) return false;

    if (!free_skill_notes) {
        if (!party::RemoveStack(inventory, kSkillInkKey, 1)) return false;
    }
    if (donor_ch->progression.HasEnemySkill(skill_id)) {
        return recipient_ch->progression.AddEnemySkill(skill_id);
    }
    return recipient_ch->progression.AddAbility(skill_id);
}

CharacterId CampMenu::ActiveMember(const CampMenuBindings& bindings) const noexcept {
    if (bindings.roster == nullptr || bindings.roster->active_members.empty()) return kInvalidCharacterId;
    const usize idx = std::min(m_member_index, bindings.roster->active_members.size() - 1u);
    return bindings.roster->active_members[idx];
}

namespace {

enum class ConsumableKind : u8 {
    HpHeal = 0,
    ApRestore = 1,
    Antidote = 2,
    Revive = 3,
    Elixir = 4,
};

[[nodiscard]] bool ContainsInsensitive(StrView hay, StrView needle) noexcept {
    if (needle.empty() || hay.size() < needle.size()) return false;
    for (usize i = 0u; i + needle.size() <= hay.size(); ++i) {
        bool match = true;
        for (usize j = 0u; j < needle.size(); ++j) {
            const char a = hay[i + j];
            const char b = needle[j];
            const char la = (a >= 'A' && a <= 'Z') ? static_cast<char>(a + ('a' - 'A')) : a;
            const char lb = (b >= 'A' && b <= 'Z') ? static_cast<char>(b + ('a' - 'A')) : b;
            if (la != lb) {
                match = false;
                break;
            }
        }
        if (match) return true;
    }
    return false;
}

[[nodiscard]] ConsumableKind ClassifyConsumable(const Item* item) noexcept {
    if (item == nullptr) return ConsumableKind::HpHeal;
    const StrView name = item->name;
    if (ContainsInsensitive(name, "ammonia") || ContainsInsensitive(name, "revive") ||
        ContainsInsensitive(name, "phoenix") || ContainsInsensitive(name, "smelling")) {
        return ConsumableKind::Revive;
    }
    if (ContainsInsensitive(name, "elixir")) return ConsumableKind::Elixir;
    if (ContainsInsensitive(name, "panacea") || ContainsInsensitive(name, "antidote") ||
        ContainsInsensitive(name, "remedy") || ContainsInsensitive(name, "eye drop") ||
        ContainsInsensitive(name, "purify")) {
        return ConsumableKind::Antidote;
    }
    if (ContainsInsensitive(name, "wisdom") || ContainsInsensitive(name, "ether") ||
        ContainsInsensitive(name, "spirit") || ContainsInsensitive(name, "magic shard")) {
        return ConsumableKind::ApRestore;
    }
    return ConsumableKind::HpHeal;
}

bool ApplyConsumableToMember(party::Character& ch, const Item* item, Str& out_status) {
    const ConsumableKind kind = ClassifyConsumable(item);
    const i64 mag = (item != nullptr && item->magnitude > 0u) ? static_cast<i64>(item->magnitude) : kDefaultItemHeal;
    const i64 max_hp = ch.stats.max_hp > 0 ? ch.stats.max_hp : ch.vitals.hp + mag;
    const i64 max_ap = ch.stats.max_ap > 0 ? ch.stats.max_ap : ch.vitals.ap + mag;
    if (kind == ConsumableKind::Revive) {
        if (ch.vitals.hp > 0) {
            out_status = "Target is already conscious.";
            return false;
        }
        const i64 revive_hp =
            (item != nullptr && item->magnitude > 0u) ? static_cast<i64>(item->magnitude) : (max_hp / kReviveHpDivisor);
        ch.vitals.hp = std::min(max_hp, std::max<i64>(1, revive_hp));
        out_status = item != nullptr ? std::format("Revived with {}.", item->name) : Str{"Revived target."};
        return true;
    }
    if (ch.vitals.hp <= 0) {
        out_status = "Cannot use on KO'd ally.";
        return false;
    }
    if (kind == ConsumableKind::ApRestore) {
        ch.vitals.ap = std::min(max_ap, ch.vitals.ap + mag);
        out_status = item != nullptr ? std::format("Used {} (+AP).", item->name) : Str{"Restored AP."};
        return true;
    }
    if (kind == ConsumableKind::Antidote) {
        ch.ailments.mask = 0u;
        ch.condition.status_mask = party::kStatusNone;
        if (item != nullptr && item->magnitude > 0u) {
            ch.vitals.hp = std::min(max_hp, ch.vitals.hp + mag);
        }
        out_status = item != nullptr ? std::format("Used {} (Cured).", item->name) : Str{"Cured ailments."};
        return true;
    }
    if (kind == ConsumableKind::Elixir) {
        ch.vitals.hp = std::min(max_hp, ch.vitals.hp + mag);
        ch.vitals.ap = std::min(max_ap, ch.vitals.ap + mag);
        ch.ailments.mask = 0u;
        ch.condition.status_mask = party::kStatusNone;
        out_status = item != nullptr ? std::format("Used {}.", item->name) : Str{"Fully restored."};
        return true;
    }
    ch.vitals.hp = std::min(max_hp, ch.vitals.hp + mag);
    out_status = item != nullptr ? std::format("Used {}.", item->name) : Str{"Used item."};
    return true;
}

[[nodiscard]] CharacterId FindMostInjuredLiving(const party::PartyRoster& roster) noexcept {
    CharacterId best = kInvalidCharacterId;
    f64 worst_ratio = 1.0;
    for (const CharacterId id : roster.active_members) {
        const auto* ch = roster.Find(id);
        if (ch == nullptr || ch->vitals.hp <= 0 || ch->stats.max_hp <= 0) continue;
        const f64 ratio = static_cast<f64>(ch->vitals.hp) / static_cast<f64>(ch->stats.max_hp);
        if (ratio < worst_ratio) {
            worst_ratio = ratio;
            best = id;
        }
    }
    return best;
}

} // namespace

bool CampMenu::QuickHeal(CampMenuBindings& bindings) {
    if (bindings.roster == nullptr || bindings.inventory == nullptr) return false;
    const CharacterId target = FindMostInjuredLiving(*bindings.roster);
    if (!target.Valid()) {
        m_status = "Party is healthy.";
        return false;
    }
    auto* ch = bindings.roster->Find(target);
    if (ch == nullptr) return false;
    for (const auto& stack : bindings.inventory->stacks) {
        if (stack.quantity <= 0) continue;
        const Item* item = FindItemByStackId(bindings.content, stack.item_id);
        if (item != nullptr && item->category != kCategoryConsumable) continue;
        if (ClassifyConsumable(item) != ConsumableKind::HpHeal) continue;
        if (party::RemoveStack(*bindings.inventory, stack.item_id, 1)) {
            return ApplyConsumableToMember(*ch, item, m_status);
        }
    }
    m_status = "No healing items.";
    return false;
}

void CampMenu::TickItem(u32 repeated, u32 pressed, CampMenuBindings& bindings) {
    if (bindings.inventory == nullptr || bindings.inventory->stacks.empty()) return;
    if ((pressed & sdk::kInputMenu) != 0u && !m_item_target_open) {
        (void)QuickHeal(bindings);
        return;
    }
    const usize count = bindings.inventory->stacks.size();
    if (m_row >= count) m_row = count - 1u;
    if (m_item_target_open) {
        TickItemTarget(repeated, pressed, bindings);
        return;
    }
    if ((repeated & sdk::kInputUp) != 0u) m_row = (m_row + count - 1u) % count;
    if ((repeated & sdk::kInputDown) != 0u) m_row = (m_row + 1u) % count;
    if ((pressed & sdk::kInputConfirm) == 0u || m_row >= count || bindings.roster == nullptr) return;
    const StrID item_id = bindings.inventory->stacks[m_row].item_id;
    const Item* item = FindItemByStackId(bindings.content, item_id);
    if (item != nullptr && item->category != kCategoryConsumable) {
        m_status = "Cannot use here.";
        return;
    }
    if (bindings.roster->active_members.size() >= 2u) {
        m_item_target_open = true;
        m_item_target_row = std::min(m_member_index, bindings.roster->active_members.size() - 1u);
        m_status = "Select target.";
        return;
    }
    auto* ch = bindings.roster->Find(ActiveMember(bindings));
    if (ch != nullptr && ApplyConsumableToMember(*ch, item, m_status)) {
        (void)party::RemoveStack(*bindings.inventory, item_id, 1);
    }
    if (!bindings.inventory->stacks.empty() && m_row >= bindings.inventory->stacks.size()) {
        m_row = bindings.inventory->stacks.size() - 1u;
    }
}

void CampMenu::TickItemTarget(u32 repeated, u32 pressed, CampMenuBindings& bindings) {
    if (bindings.roster == nullptr || bindings.roster->active_members.empty()) {
        m_item_target_open = false;
        return;
    }
    const usize n = bindings.roster->active_members.size();
    if (m_item_target_row >= n) m_item_target_row = 0u;
    if ((repeated & (sdk::kInputUp | sdk::kInputLeft)) != 0u) m_item_target_row = (m_item_target_row + n - 1u) % n;
    if ((repeated & (sdk::kInputDown | sdk::kInputRight)) != 0u) m_item_target_row = (m_item_target_row + 1u) % n;
    if ((pressed & sdk::kInputConfirm) == 0u) return;
    const CharacterId target = bindings.roster->active_members[m_item_target_row];
    auto* ch = bindings.roster->Find(target);
    const StrID item_id = bindings.inventory->stacks[m_row].item_id;
    const Item* item = FindItemByStackId(bindings.content, item_id);
    if (ch != nullptr && ApplyConsumableToMember(*ch, item, m_status)) {
        (void)party::RemoveStack(*bindings.inventory, item_id, 1);
    }
    m_item_target_open = false;
    if (!bindings.inventory->stacks.empty() && m_row >= bindings.inventory->stacks.size()) {
        m_row = bindings.inventory->stacks.size() - 1u;
    }
}

namespace {

bool ApplyEquipCandidate(CampMenuBindings& bindings, CharacterId member, EquipSlot slot, const Item& candidate,
                         StrID stack_id, Str& out_status) {
    const u32 char_bit = MemberCharBit(*bindings.roster, member);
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

namespace {

[[nodiscard]] CharacterId PickFieldHealTarget(const CampMenuBindings& bindings, CharacterId caster,
                                              bool prefer_ko) noexcept {
    if (bindings.roster == nullptr) return caster;
    CharacterId best = caster;
    f64 worst_ratio = 2.0;
    for (const CharacterId m : bindings.roster->active_members) {
        const auto* ch = bindings.roster->Find(m);
        if (ch == nullptr) continue;
        if (prefer_ko && ch->vitals.hp <= 0) return m;
        if (!prefer_ko && ch->vitals.hp > 0) {
            const f64 max_hp = static_cast<f64>(std::max<i64>(1, ch->stats.max_hp));
            const f64 ratio = static_cast<f64>(ch->vitals.hp) / max_hp;
            if (ratio < worst_ratio) {
                worst_ratio = ratio;
                best = m;
            }
        }
    }
    return best;
}

[[nodiscard]] bool IsFieldHealAbility(const Ability& ab) noexcept {
    constexpr u32 kAbilityFlagHeal = 1u << 0u;
    constexpr u32 kAbilityHeal = 70u;
    constexpr u32 kAbilityVigor = 74u;
    constexpr u32 kAbilityCure = 168u;
    constexpr u32 kAbilityHealSkill = 174u;
    constexpr u32 kAbilityVigorSkill = 178u;
    if ((ab.flags & kAbilityFlagHeal) != 0u) return true;
    return (ab.id >= kAbilityHeal && ab.id <= kAbilityVigor) || ab.id == kAbilityCure ||
           (ab.id >= kAbilityHealSkill && ab.id <= kAbilityVigorSkill);
}

[[nodiscard]] i64 ComputeFieldCurePower(const party::PartyRoster* roster, CharacterId caster,
                                        const GameContent* content) noexcept {
    i64 caster_int = 0;
    if (roster != nullptr) {
        if (const auto* ch = roster->Find(caster)) {
            caster_int = std::max<i64>(0, ch->stats.intelligence);
        }
    }
    if (content != nullptr) {
        for (const auto& ab : content->abilities) {
            if (IsFieldHealAbility(ab)) {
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

[[nodiscard]] CharacterId PickFieldStatusTarget(const CampMenuBindings& bindings, CharacterId caster) noexcept {
    if (bindings.roster == nullptr) return caster;
    for (const CharacterId m : bindings.roster->active_members) {
        const auto* ch = bindings.roster->Find(m);
        if (ch != nullptr && ch->ailments.mask != 0u) return m;
    }
    return caster;
}

} // namespace

CampMenuResult CampMenu::TickMagic(u32 repeated, u32 pressed, CampMenuBindings& bindings) {
    if ((repeated & sdk::kInputUp) != 0u) m_row = (m_row + kFieldMagicRowCount - 1u) % kFieldMagicRowCount;
    if ((repeated & sdk::kInputDown) != 0u) m_row = (m_row + 1u) % kFieldMagicRowCount;
    if ((pressed & sdk::kInputConfirm) != 0u) {
        const CharacterId caster = ActiveMember(bindings);
        if (m_row == 0u) {
            const CharacterId target = PickFieldHealTarget(bindings, caster, false);
            const i64 power = ComputeFieldCurePower(bindings.roster, caster, bindings.content);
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
            const CharacterId target = PickFieldStatusTarget(bindings, caster);
            (void)CastFieldMagic(FieldMagicKind::Purify, kPurifyDefaultApCost, 0, caster, target, bindings);
        } else if (m_row == kFieldMagicRowRevive) {
            const CharacterId target = PickFieldHealTarget(bindings, caster, true);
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
    if (bindings.roster == nullptr) return;
    const CharacterId donor = ActiveMember(bindings);
    const auto* donor_ch = bindings.roster->Find(donor);
    if (donor_ch == nullptr) return;
    const auto& skills = donor_ch->progression.learned_enemy_skills;
    if (skills.empty()) {
        m_row = 0u;
        return;
    }

    const usize count = skills.size();
    if (m_row >= count) m_row = count - 1u;
    if ((repeated & sdk::kInputUp) != 0u) m_row = (m_row + count - 1u) % count;
    if ((repeated & sdk::kInputDown) != 0u) m_row = (m_row + 1u) % count;
    if ((pressed & sdk::kInputConfirm) == 0u) return;

    const u32 skill_id = skills[m_row];
    const CharacterId recipient = FindSkillRecipient(*bindings.roster, donor, skill_id);
    if (!recipient.Valid() || bindings.inventory == nullptr) {
        m_status = "Need Skill Ink or recipient.";
        return;
    }
    if (const auto* dest = bindings.roster->Find(recipient);
        dest != nullptr && dest->progression.HasAnySkill(skill_id)) {
        m_status = "Already learned.";
        return;
    }
    if (TransferSkillNote(*bindings.roster, *bindings.inventory, donor, recipient, skill_id,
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
    const bool step_left = (pressed & sdk::kInputLeft) != 0u;
    const bool step_right = (pressed & (sdk::kInputRight | sdk::kInputConfirm)) != 0u;
    if (!step_left && !step_right) return CampMenuResult::Active;
    switch (m_row) {
    case kConfigRowSkin:
        bindings.config->window_skin = static_cast<u8>(
            (bindings.config->window_skin + (step_left ? (kMaxWindowSkins - 1u) : 1u)) % kMaxWindowSkins);
        break;
    case kConfigRowSpeed:
        bindings.config->message_speed = static_cast<u8>(
            (bindings.config->message_speed + (step_left ? (kMaxMessageSpeeds - 1u) : 1u)) % kMaxMessageSpeeds);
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

void CampMenu::RecordMemory(const CampMenuBindings& bindings) noexcept {
    if (bindings.config == nullptr || !bindings.config->cursor_memory) return;
    m_cursor_memory.tab_rows[static_cast<usize>(m_tab)] = m_row;
    m_cursor_memory.last_tab = static_cast<usize>(m_tab);
    m_cursor_memory.last_member = m_member_index;
    SyncMemoryToBindings(bindings);
}

CampMenuResult CampMenu::HandleCancel(const CampMenuBindings& bindings) noexcept {
    m_last_sfx = CampMenuSfx::Cancel;
    const bool sub_open =
        (m_tab == CampMenuTab::Equip && m_equip_picker_open) || (m_tab == CampMenuTab::Item && m_item_target_open);
    if (sub_open) {
        ResetSubmenus();
        return CampMenuResult::Active;
    }
    RecordMemory(bindings);
    m_open = false;
    return CampMenuResult::Closed;
}

CampMenuResult CampMenu::Tick(u32 repeated, u32 pressed, CampMenuBindings& bindings) {
    m_last_sfx = CampMenuSfx::None;
    if (!m_open) return CampMenuResult::Closed;
    if (m_needs_memory_restore) {
        m_needs_memory_restore = false;
        if (bindings.config != nullptr && bindings.config->cursor_memory) {
            SyncMemoryFromBindings(bindings);
            m_row = m_cursor_memory.tab_rows[static_cast<usize>(m_tab)];
            m_member_index = m_cursor_memory.last_member;
        }
    }
    if ((pressed & sdk::kInputCancel) != 0u) return HandleCancel(bindings);

    constexpr auto kTabCount = static_cast<usize>(CampMenuTab::Count);
    if ((pressed & (sdk::kInputPrevious | sdk::kInputNext)) != 0u) {
        const usize delta = (pressed & sdk::kInputPrevious) != 0u ? (kTabCount - 1u) : 1u;
        SwitchTab(static_cast<CampMenuTab>((static_cast<usize>(m_tab) + delta) % kTabCount), bindings);
        m_last_sfx = CampMenuSfx::Cursor;
        return CampMenuResult::Active;
    }

    if ((repeated & (sdk::kInputUp | sdk::kInputDown)) != 0u)
        m_last_sfx = CampMenuSfx::Cursor;
    else if ((pressed & sdk::kInputConfirm) != 0u)
        m_last_sfx = CampMenuSfx::Confirm;

    CampMenuResult res = CampMenuResult::Active;
    switch (m_tab) {
    case CampMenuTab::Item:
        TickItem(repeated, pressed, bindings);
        break;
    case CampMenuTab::Equip:
        TickEquip(repeated, pressed, bindings);
        break;
    case CampMenuTab::Magic:
        res = TickMagic(repeated, pressed, bindings);
        break;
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
        res = TickConfig(repeated, pressed, bindings);
        break;
    case CampMenuTab::Count:
        break;
    }
    RecordMemory(bindings);
    return res;
}

} // namespace bof3::menu
