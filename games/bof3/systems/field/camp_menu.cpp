#include <bof3/systems/core/dispatch_table.hpp>
#include <bof3/systems/party/masters.hpp>

#include "camp_menu_internal.hpp"

#include <algorithm>
#include <array>
#include <format>

namespace bof3::menu {
using namespace ::core::literals;
using ::core::StrID;
namespace {

constexpr u8 kMaxWindowSkins = 4u;
constexpr u8 kMaxMessageSpeeds = 3u;
constexpr u8 kMaxWindowCluts = 4u;
constexpr u8 kMaxControllerPresets = 3u;
constexpr usize kConfigRowSkin = 0u;
constexpr usize kConfigRowSpeed = 1u;
constexpr usize kConfigRowStereo = 2u;
constexpr usize kConfigRowCursor = 3u;
constexpr usize kConfigRowVibration = 4u;
constexpr usize kConfigRowWindowClut = 5u;
constexpr usize kConfigRowAutoRun = 6u;
constexpr usize kConfigRowController = 7u;
constexpr usize kConfigRowDevRoom = 8u;
constexpr usize kConfigRowCount = 8u;
constexpr usize kConfigRowCountWithDevRoom = 9u;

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
    m_warp_picker_open = false;
    m_warp_picker_row = 0u;
    m_order_swap_from.reset();
}

SkillNoteBook& CampMenu::ResolveSkillNotes(CampMenuBindings& bindings) noexcept {
    return bindings.skill_notes != nullptr ? *bindings.skill_notes : m_skill_notes;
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
    constexpr auto kTabCount = static_cast<usize>(CampMenuTab::Count);
    m_tab = static_cast<CampMenuTab>(memory.last_tab < kTabCount ? memory.last_tab : 0u);
    m_member_index = memory.last_member;
    m_row = m_cursor_memory.tab_rows[static_cast<usize>(m_tab)];
    m_needs_memory_restore = false;
    ResetSubmenus();
}

void CampMenu::SwitchTab(CampMenuTab next_tab, const CampMenuBindings& bindings) noexcept {
    constexpr auto kTabCount = static_cast<usize>(CampMenuTab::Count);
    const auto prev_idx = static_cast<usize>(m_tab);
    const auto next_idx = static_cast<usize>(next_tab);
    if (next_idx >= kTabCount) return;
    const bool keep_cursor = bindings.config != nullptr && bindings.config->cursor_memory;
    if (keep_cursor) {
        m_cursor_memory.tab_rows[prev_idx] = m_row;
    }
    m_tab = next_tab;
    m_sub_tab = CampSubTab::Main;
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
    m_sub_tab = CampSubTab::Main;
    m_row = 0u;
    m_needs_memory_restore = true;
    ResetSubmenus();
    m_status.clear();
    m_last_magic = {};
}

void CampMenu::SelectTab(CampMenuTab tab) noexcept {
    if (static_cast<u8>(tab) < static_cast<u8>(CampMenuTab::Count)) {
        m_tab = tab;
        m_sub_tab = CampSubTab::Main;
        m_row = 0u;
        m_needs_memory_restore = false;
        ResetSubmenus();
    }
}

void CampMenu::SelectSubTab(CampSubTab sub_tab) noexcept {
    m_sub_tab = sub_tab;
    m_row = 0u;
    ResetSubmenus();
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
    constexpr std::array<StrView, kRetailEquipSlotCount> kNames{"Weapon", "Shield",      "Helm",
                                                                "Armor",  "Accessory 1", "Accessory 2"};
    const auto idx = static_cast<usize>(slot);
    return idx < kNames.size() ? kNames[idx] : "Weapon";
}

StrView CampMenu::TabName(CampMenuTab tab) noexcept {
    constexpr std::array<StrView, static_cast<usize>(CampMenuTab::Count)> kNames{"Item", "Equip", "Magic", "Status",
                                                                                 "Form", "Skill", "Config"};
    const auto idx = static_cast<usize>(tab);
    return idx < kNames.size() ? kNames[idx] : "Item";
}

StrView CampMenu::SubTabName(CampSubTab sub_tab) noexcept {
    switch (sub_tab) {
    case CampSubTab::Main:
        return "Main";
    case CampSubTab::VitalItems:
        return "Vital Items";
    case CampSubTab::PartyOrder:
        return "Order";
    case CampSubTab::DragonGenes:
        return "Genes";
    case CampSubTab::SkillNotesVault:
        return "Skill Notes";
    }
    return "Main";
}

std::vector<u32> CampMenu::CollectVitalItems(const party::Inventory& inventory) {
    return inventory.vital_items;
}

std::vector<party::GeneId> CampMenu::CollectUnlockedGenes(const party::PartyRoster& roster, CharacterId member) {
    std::vector<party::GeneId> out{};
    const auto* ch = roster.Find(member);
    if (ch == nullptr) return out;
    const party::DragonCatalog catalog{};
    for (const auto& gene : catalog.Genes()) {
        const auto bit = static_cast<usize>(gene.id);
        const bool by_flag = bit < ch->dragon_genes.gene_flags.size() && ch->dragon_genes.gene_flags.Test(bit);
        bool by_id = false;
        const StrID slug_id(gene.slug);
        for (const StrID unlocked : ch->dragon_genes.unlocked_genes) {
            if (unlocked == slug_id || unlocked == StrID(gene.name)) {
                by_id = true;
                break;
            }
        }
        if (by_flag || by_id) out.push_back(gene.id);
    }
    return out;
}

bool CampMenu::SwapPartyOrder(party::PartyRoster& roster, usize index_a, usize index_b) noexcept {
    if (index_a >= roster.active_members.size() || index_b >= roster.active_members.size() || index_a == index_b) {
        return false;
    }
    std::swap(roster.active_members[index_a], roster.active_members[index_b]);
    roster.leader = roster.active_members.front();
    for (usize i = 0u; i < roster.active_members.size(); ++i) {
        if (auto* ch = roster.Find(roster.active_members[i])) {
            ch->combatant.slot = static_cast<u32>(i);
        }
    }
    return true;
}

StrView CampMenu::FormationName(battle::FormationId formation) noexcept {
    constexpr std::array<StrView, battle::kFormationCount> kNames{"Normal", "Attack", "Defense",
                                                                  "Chain",  "Magic",  "Refuge"};
    const auto idx = static_cast<usize>(formation);
    return idx < kNames.size() ? kNames[idx] : "Normal";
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

CharacterId CampMenu::ActiveMember(const CampMenuBindings& bindings) const noexcept {
    if (bindings.roster == nullptr || bindings.roster->active_members.empty()) return kInvalidCharacterId;
    const usize idx = std::min(m_member_index, bindings.roster->active_members.size() - 1u);
    return bindings.roster->active_members[idx];
}

void CampMenu::TickVitalItems(u32 repeated, u32 pressed, CampMenuBindings& bindings) {
    if ((pressed & (sdk::kInputLeft | sdk::kInputRight)) != 0u) {
        m_sub_tab = CampSubTab::Main;
        m_row = 0u;
        m_last_sfx = CampMenuSfx::Cursor;
        return;
    }
    if (bindings.inventory == nullptr || bindings.inventory->vital_items.empty()) {
        m_row = 0u;
        if ((pressed & sdk::kInputConfirm) != 0u) m_status = "No Vital Items.";
        return;
    }
    const usize count = bindings.inventory->vital_items.size();
    if (m_row >= count) m_row = count - 1u;
    if ((repeated & sdk::kInputUp) != 0u) m_row = (m_row + count - 1u) % count;
    if ((repeated & sdk::kInputDown) != 0u) m_row = (m_row + 1u) % count;
    if ((pressed & sdk::kInputConfirm) != 0u) {
        const u32 vital_id = bindings.inventory->vital_items[m_row];
        m_status = std::format("Vital Item: {}.", party::VitalItemName(vital_id));
    }
}

void CampMenu::TickItem(u32 repeated, u32 pressed, CampMenuBindings& bindings) {
    if (m_sub_tab == CampSubTab::VitalItems) {
        TickVitalItems(repeated, pressed, bindings);
        return;
    }
    if (!m_item_target_open && (pressed & (sdk::kInputLeft | sdk::kInputRight)) != 0u) {
        m_sub_tab = CampSubTab::VitalItems;
        m_row = 0u;
        m_last_sfx = CampMenuSfx::Cursor;
        m_status = "Vital Items";
        return;
    }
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
    if (item != nullptr && item->category != internal::kCategoryConsumable) {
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
    if (ch != nullptr && internal::ApplyConsumableToMember(*ch, item, m_status)) {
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
    if (ch != nullptr && internal::ApplyConsumableToMember(*ch, item, m_status)) {
        (void)party::RemoveStack(*bindings.inventory, item_id, 1);
    }
    m_item_target_open = false;
    if (!bindings.inventory->stacks.empty() && m_row >= bindings.inventory->stacks.size()) {
        m_row = bindings.inventory->stacks.size() - 1u;
    }
}

void CampMenu::TickStatus(u32 repeated, u32 pressed, CampMenuBindings& bindings) {
    if ((pressed & (sdk::kInputLeft | sdk::kInputRight)) != 0u) {
        m_sub_tab = m_sub_tab == CampSubTab::DragonGenes ? CampSubTab::Main : CampSubTab::DragonGenes;
        m_row = 0u;
        m_last_sfx = CampMenuSfx::Cursor;
        m_status = m_sub_tab == CampSubTab::DragonGenes ? "Dragon Genes" : "Status";
        return;
    }
    if (bindings.roster == nullptr || bindings.roster->active_members.empty()) return;
    if (m_sub_tab == CampSubTab::DragonGenes) {
        const auto genes = CollectUnlockedGenes(*bindings.roster, ActiveMember(bindings));
        if (genes.empty()) {
            m_row = 0u;
            if ((pressed & sdk::kInputConfirm) != 0u) m_status = "No Dragon Genes unlocked.";
            return;
        }
        const usize count = genes.size();
        if (m_row >= count) m_row = count - 1u;
        if ((repeated & sdk::kInputUp) != 0u) m_row = (m_row + count - 1u) % count;
        if ((repeated & sdk::kInputDown) != 0u) m_row = (m_row + 1u) % count;
        if ((pressed & sdk::kInputConfirm) != 0u) {
            const party::DragonCatalog catalog{};
            const auto& g = catalog.Gene(genes[m_row]);
            m_status = std::format("Gene: {} ({} AP)", g.name.empty() ? g.slug : StrView{g.name}, g.ap_cost);
        }
        return;
    }
    const usize n = bindings.roster->active_members.size();
    if ((repeated & sdk::kInputUp) != 0u) m_member_index = (m_member_index + n - 1u) % n;
    if ((repeated & sdk::kInputDown) != 0u) m_member_index = (m_member_index + 1u) % n;
}

void CampMenu::TickPartyOrder(u32 repeated, u32 pressed, CampMenuBindings& bindings) {
    if (bindings.roster == nullptr || bindings.roster->active_members.empty()) return;
    if (!m_order_swap_from.has_value() && (pressed & (sdk::kInputLeft | sdk::kInputRight)) != 0u) {
        m_sub_tab = CampSubTab::Main;
        m_row = 0u;
        m_last_sfx = CampMenuSfx::Cursor;
        return;
    }
    const usize count = bindings.roster->active_members.size();
    if (m_row >= count) m_row = count - 1u;
    if ((repeated & sdk::kInputUp) != 0u) m_row = (m_row + count - 1u) % count;
    if ((repeated & sdk::kInputDown) != 0u) m_row = (m_row + 1u) % count;
    if ((pressed & sdk::kInputConfirm) == 0u) return;
    if (!m_order_swap_from.has_value()) {
        m_order_swap_from = m_row;
        m_status = "Select member to swap with.";
        return;
    }
    const usize first = *m_order_swap_from;
    m_order_swap_from.reset();
    if (SwapPartyOrder(*bindings.roster, first, m_row)) {
        m_status = "Party order updated.";
    } else {
        m_status = "Order unchanged.";
    }
}

void CampMenu::TickFormation(u32 repeated, u32 pressed, CampMenuBindings& bindings) {
    if (m_sub_tab == CampSubTab::PartyOrder) {
        TickPartyOrder(repeated, pressed, bindings);
        return;
    }
    if ((pressed & (sdk::kInputLeft | sdk::kInputRight)) != 0u) {
        m_sub_tab = CampSubTab::PartyOrder;
        m_row = 0u;
        m_order_swap_from.reset();
        m_last_sfx = CampMenuSfx::Cursor;
        m_status = "Party Order";
        return;
    }
    auto idx = static_cast<usize>(m_formation);
    if ((repeated & sdk::kInputUp) != 0u) idx = (idx + battle::kFormationCount - 1u) % battle::kFormationCount;
    if ((repeated & sdk::kInputDown) != 0u) idx = (idx + 1u) % battle::kFormationCount;
    m_formation = static_cast<battle::FormationId>(idx);
    if ((pressed & sdk::kInputConfirm) != 0u) {
        if (!party::MasterRoster::IsFormationUnlocked(bindings.unlocked_formations_mask, m_formation)) {
            m_status = "Formation locked.";
            return;
        }
        m_status = std::format("Formation set to {}.", FormationName(m_formation));
    }
}

void CampMenu::TickSkill(u32 repeated, u32 pressed, CampMenuBindings& bindings) {
    if (bindings.roster == nullptr) return;
    if ((pressed & (sdk::kInputLeft | sdk::kInputRight)) != 0u) {
        m_sub_tab = m_sub_tab == CampSubTab::SkillNotesVault ? CampSubTab::Main : CampSubTab::SkillNotesVault;
        m_row = 0u;
        m_last_sfx = CampMenuSfx::Cursor;
        m_status = m_sub_tab == CampSubTab::SkillNotesVault ? "Skill Notes Vault" : "Skills";
        return;
    }
    SkillNoteBook& notes = ResolveSkillNotes(bindings);
    const CharacterId active = ActiveMember(bindings);
    if (m_sub_tab == CampSubTab::SkillNotesVault) {
        if (notes.skill_ids.empty()) {
            m_row = 0u;
            if ((pressed & sdk::kInputConfirm) != 0u) m_status = "Skill Notes empty.";
            return;
        }
        const usize count = notes.skill_ids.size();
        if (m_row >= count) m_row = count - 1u;
        if ((repeated & sdk::kInputUp) != 0u) m_row = (m_row + count - 1u) % count;
        if ((repeated & sdk::kInputDown) != 0u) m_row = (m_row + 1u) % count;
        if ((pressed & sdk::kInputConfirm) != 0u) {
            const u32 skill_id = notes.skill_ids[m_row];
            if (WithdrawSkillNote(*bindings.roster, notes, active, skill_id)) {
                m_status = "Equipped skill from Skill Notes.";
                if (!notes.skill_ids.empty() && m_row >= notes.skill_ids.size()) m_row = notes.skill_ids.size() - 1u;
            } else {
                m_status = "Already learned.";
            }
        }
        return;
    }

    const auto* donor_ch = bindings.roster->Find(active);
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

    if ((pressed & sdk::kInputAction) != 0u && bindings.inventory != nullptr) {
        const u32 skill_id = skills[m_row];
        if (DepositSkillNote(*bindings.roster, *bindings.inventory, notes, active, skill_id,
                             bindings.free_skill_notes)) {
            m_status = "Recorded to Skill Notes.";
            if (!donor_ch->progression.learned_enemy_skills.empty() &&
                m_row >= donor_ch->progression.learned_enemy_skills.size()) {
                m_row = donor_ch->progression.learned_enemy_skills.size() - 1u;
            }
        } else {
            m_status = "Need Skill Ink.";
        }
        return;
    }
    if ((pressed & sdk::kInputConfirm) == 0u) return;

    const u32 skill_id = skills[m_row];
    const CharacterId recipient = FindSkillRecipient(*bindings.roster, active, skill_id);
    if (!recipient.Valid() || bindings.inventory == nullptr) {
        m_status = "Need Skill Ink or recipient.";
        return;
    }
    if (const auto* dest = bindings.roster->Find(recipient);
        dest != nullptr && dest->progression.HasAnySkill(skill_id)) {
        m_status = "Already learned.";
        return;
    }
    if (TransferSkillNote(*bindings.roster, *bindings.inventory, active, recipient, skill_id,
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
    if ((pressed & sdk::kInputMenu) != 0u) {
        // Retail Menu_ConfigChooseHeader default reset (menu/start/08/menu_config.c).
        *bindings.config = CampMenuConfig{};
        m_status = "Config reset to defaults.";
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
    case kConfigRowWindowClut:
        bindings.config->window_clut = static_cast<u8>(
            (bindings.config->window_clut + (step_left ? (kMaxWindowCluts - 1u) : 1u)) % kMaxWindowCluts);
        break;
    case kConfigRowAutoRun:
        bindings.config->auto_run = !bindings.config->auto_run;
        break;
    case kConfigRowController:
        bindings.config->controller_preset =
            static_cast<u8>((bindings.config->controller_preset + (step_left ? (kMaxControllerPresets - 1u) : 1u)) %
                            kMaxControllerPresets);
        break;
    default:
        break;
    }
    return CampMenuResult::Active;
}

void CampMenu::RecordMemory(const CampMenuBindings& bindings) noexcept {
    if (bindings.config == nullptr || !bindings.config->cursor_memory) return;
    m_cursor_memory.tab_rows[static_cast<usize>(m_tab)] = m_row;
    m_cursor_memory.last_tab = static_cast<usize>(m_tab);
    m_cursor_memory.last_member = m_member_index;
    SyncMemoryToBindings(bindings);
}

CampMenuResult CampMenu::HandleCancel(const CampMenuBindings& bindings) noexcept {
    m_last_sfx = CampMenuSfx::Cancel;
    const bool sub_open = (m_tab == CampMenuTab::Equip && m_equip_picker_open) ||
                          (m_tab == CampMenuTab::Item && m_item_target_open) ||
                          (m_tab == CampMenuTab::Magic && m_warp_picker_open) ||
                          (m_tab == CampMenuTab::Formation && m_order_swap_from.has_value());
    if (sub_open) {
        ResetSubmenus();
        return CampMenuResult::Active;
    }
    if (m_sub_tab != CampSubTab::Main) {
        m_sub_tab = CampSubTab::Main;
        m_row = 0u;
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

    struct CampTickCtx {
        CampMenu* self = nullptr;
        u32 repeated = 0u;
        u32 pressed = 0u;
        CampMenuBindings* bindings = nullptr;
        CampMenuResult result = CampMenuResult::Active;
    };
    using CampTabHandler = void (*)(CampTickCtx&);
    constexpr std::array<CampTabHandler, kTabCount> kTabHandlers{{
        [](CampTickCtx& c) { c.self->TickItem(c.repeated, c.pressed, *c.bindings); },
        [](CampTickCtx& c) { c.self->TickEquip(c.repeated, c.pressed, *c.bindings); },
        [](CampTickCtx& c) { c.result = c.self->TickMagic(c.repeated, c.pressed, *c.bindings); },
        [](CampTickCtx& c) { c.self->TickStatus(c.repeated, c.pressed, *c.bindings); },
        [](CampTickCtx& c) { c.self->TickFormation(c.repeated, c.pressed, *c.bindings); },
        [](CampTickCtx& c) { c.self->TickSkill(c.repeated, c.pressed, *c.bindings); },
        [](CampTickCtx& c) { c.result = c.self->TickConfig(c.repeated, c.pressed, *c.bindings); },
    }};
    CampTickCtx ctx{
        .self = this,
        .repeated = repeated,
        .pressed = pressed,
        .bindings = &bindings,
        .result = CampMenuResult::Active,
    };
    (void)DispatchByteFrom(kTabHandlers, 0u, static_cast<usize>(m_tab), ctx);
    RecordMemory(bindings);
    return ctx.result;
}

} // namespace bof3::menu
