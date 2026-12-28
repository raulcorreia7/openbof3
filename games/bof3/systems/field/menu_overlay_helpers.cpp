#include <bof3/systems/field/menu_overlay_helpers.hpp>

#include <algorithm>

namespace bof3::field {

using namespace ::core;
namespace {

constexpr u32 kAccessoryShopCategory = 3u;
constexpr u32 kAttackFormationBit = static_cast<u32>(battle::FormationId::Attack);
constexpr u32 kChainFormationBit = static_cast<u32>(battle::FormationId::Chain);
constexpr u32 kRefugeFormationBit = static_cast<u32>(battle::FormationId::Refuge);
constexpr u32 kShisuBaseToppingScore = 15u;
constexpr u32 kShisuToppingMultiplier = 5u;
constexpr u8 kMaxElementResistance = 7u;

} // namespace

// ---------------------------------------------------------------------------
// 1. GeneSpliceMenuController
// ---------------------------------------------------------------------------

void GeneSpliceMenuController::Open(const party::DragonCatalog* catalog, Span<const party::GeneId> unlocked_genes) {
    m_catalog = catalog;
    m_unlocked.assign(unlocked_genes.begin(), unlocked_genes.end());
    ClearSelection();
    m_open = true;
}

void GeneSpliceMenuController::ClearSelection() noexcept {
    m_selected.fill(party::GeneId::Empty);
}

usize GeneSpliceMenuController::SelectedCount() const noexcept {
    usize n = 0u;
    for (const auto g : m_selected) {
        if (g != party::GeneId::Empty) ++n;
    }
    return n;
}

bool GeneSpliceMenuController::ToggleGene(party::GeneId gene) {
    if (!m_open || gene == party::GeneId::Empty) return false;
    if (std::ranges::find(m_unlocked, gene) == m_unlocked.end()) return false;

    // If already selected, remove it and compact slots.
    for (usize i = 0u; i < m_selected.size(); ++i) {
        if (m_selected[i] == gene) {
            for (usize j = i; j + 1u < m_selected.size(); ++j) {
                m_selected[j] = m_selected[j + 1u];
            }
            m_selected.back() = party::GeneId::Empty;
            return true;
        }
    }

    // Otherwise append into first empty slot (max 3 genes).
    for (auto& slot : m_selected) {
        if (slot == party::GeneId::Empty) {
            slot = gene;
            return true;
        }
    }
    return false;
}

party::DragonSpliceResult GeneSpliceMenuController::Preview(Span<const u8> living_other_char_ids) const {
    if (m_catalog == nullptr) return {};
    return m_catalog->ResolveSplice(m_selected, living_other_char_ids);
}

Opt<party::DragonSpliceResult> GeneSpliceMenuController::Confirm(Span<const u8> living_other_char_ids) {
    if (!m_open || m_catalog == nullptr || SelectedCount() == 0u) return std::nullopt;
    const auto result = m_catalog->ResolveSplice(m_selected, living_other_char_ids);
    m_open = false;
    return result;
}

// ---------------------------------------------------------------------------
// 2. MasterMenuController
// ---------------------------------------------------------------------------

void MasterMenuController::Open(const party::MasterRoster* roster, party::MasterId active_master) {
    m_roster = roster;
    m_active_master = active_master;
    m_open = true;
}

bool MasterMenuController::EnrollMember(party::PartyRoster& roster, CharacterId member) const {
    if (!m_open || !roster.Contains(member)) return false;
    party::MasterRoster::Enroll(roster, member, m_active_master);
    return true;
}

bool MasterMenuController::QuitMaster(party::PartyRoster& roster, CharacterId member) const {
    if (!m_open || !roster.Contains(member)) return false;
    party::MasterRoster::Quit(roster, member);
    return true;
}

MasterStatusView MasterMenuController::InspectMember(const party::PartyRoster& roster, CharacterId member) const {
    MasterStatusView view{};
    view.master_id = m_active_master;
    if (m_roster != nullptr) {
        const auto& rec = m_roster->Get(m_active_master);
        view.name = rec.name;
        view.stat_deltas = rec.deltas;
        view.special_reward = rec.special_reward;
        if (const auto* ch = roster.Find(member);
            ch != nullptr && ch->apprenticeship.current_master == m_active_master) {
            const auto& app = ch->apprenticeship;
            view.levels_under_master = app.levels_under_master;
            view.special_reward_ready =
                (rec.special_reward != party::MasterSpecialRewardKind::None && !app.special_reward_claimed &&
                 app.levels_under_master >= rec.special_reward_levels);
        }
    }
    return view;
}

namespace {

bool GrantMasterSpecialReward(party::MasterSpecialRewardKind kind, party::Inventory* inventory,
                              u32* out_formation_flags) {
    switch (kind) {
    case party::MasterSpecialRewardKind::GrantCupidsLyre:
        if (inventory != nullptr) {
            (void)party::AddStack(
                *inventory, menu::ShopController::ItemStackId(kAccessoryShopCategory, party::kCupidsLyreAccessoryId),
                1);
        }
        return true;
    case party::MasterSpecialRewardKind::UnlockAttackFormation:
        if (out_formation_flags != nullptr) *out_formation_flags |= (1u << kAttackFormationBit);
        return true;
    case party::MasterSpecialRewardKind::UnlockChainFormation:
        if (out_formation_flags != nullptr) *out_formation_flags |= (1u << kChainFormationBit);
        return true;
    case party::MasterSpecialRewardKind::UnlockRefugeFormation:
        if (out_formation_flags != nullptr) *out_formation_flags |= (1u << kRefugeFormationBit);
        return true;
    case party::MasterSpecialRewardKind::None:
        return false;
    }
    return false;
}

} // namespace

bool MasterMenuController::ClaimSpecialReward(party::PartyRoster& roster, CharacterId member,
                                              party::Inventory* inventory, u32* out_formation_flags) const {
    if (!m_open || m_roster == nullptr) return false;
    auto* ch = roster.Find(member);
    if (ch == nullptr) return false;
    auto& app = ch->apprenticeship;
    if (app.current_master != m_active_master || app.special_reward_claimed) return false;
    const auto& rec = m_roster->Get(m_active_master);
    if (rec.special_reward == party::MasterSpecialRewardKind::None ||
        app.levels_under_master < rec.special_reward_levels) {
        return false;
    }
    app.special_reward_claimed = true;
    return GrantMasterSpecialReward(rec.special_reward, inventory, out_formation_flags);
}

// ---------------------------------------------------------------------------
// 3. SkillInkMenuController
// ---------------------------------------------------------------------------

void SkillInkMenuController::Open(bool free_skill_ink) noexcept {
    m_free_skill_ink = free_skill_ink;
    m_open = true;
}

bool SkillInkMenuController::TransferSkill(party::PartyRoster& roster, party::Inventory& inventory, CharacterId donor,
                                           CharacterId recipient, u32 skill_id) const {
    if (!m_open) return false;
    return menu::CampMenu::TransferSkillNote(roster, inventory, donor, recipient, skill_id, m_free_skill_ink);
}

bool SkillInkMenuController::SwapPartySlots(party::PartyRoster& roster, usize slot_a, usize slot_b) const {
    if (!m_open) return false;
    if (slot_a >= roster.active_members.size() || slot_b >= roster.active_members.size() || slot_a == slot_b) {
        return false;
    }
    std::swap(roster.active_members[slot_a], roster.active_members[slot_b]);
    return true;
}

// ---------------------------------------------------------------------------
// 4. SubmenuOverlayController
// ---------------------------------------------------------------------------

void SubmenuOverlayController::OpenShop(u32 store_index, const GameContent& content, const menu::ShopConfig& cfg) {
    m_shop.Open(store_index, content, cfg);
    m_kind = SubmenuKind::Shop;
}

void SubmenuOverlayController::OpenInn(const menu::InnOffer& offer) {
    m_inn.Open(offer);
    m_kind = SubmenuKind::Inn;
}

void SubmenuOverlayController::OpenSave(save::MemoryCardPort port) {
    m_save_browser.SelectPort(port);
    m_kind = SubmenuKind::Save;
}

void SubmenuOverlayController::OpenShisu() noexcept {
    m_shisu = {};
    m_kind = SubmenuKind::Shisu;
}

void SubmenuOverlayController::OpenBate(u32 contestant_id) noexcept {
    m_bate_contestant = contestant_id;
    m_bate_slot = menu::EquipSlot::Weapon;
    m_kind = SubmenuKind::Bate;
}

Expected<u32, save::MemoryCardError> SubmenuOverlayController::SaveToSlot(u32 slot_1_based,
                                                                          const save::RetailSaveData& data) {
    m_save_browser.SelectSlot(slot_1_based);
    return m_save_browser.SaveToSelected(data);
}

Expected<save::DecodedPs1SaveBlock, save::MemoryCardError>
SubmenuOverlayController::LoadFromSlot(u32 slot_1_based) const {
    return save::ReadRetailSaveFromCard(m_save_browser.CardBytes(m_save_browser.ActivePort()), slot_1_based);
}

bool SubmenuOverlayController::AddShisuTopping(u8 topping_id) {
    if (m_kind != SubmenuKind::Shisu || m_shisu.completed || m_shisu.count >= m_shisu.toppings.size()) return false;
    m_shisu.toppings[m_shisu.count++] = topping_id;
    return true;
}

u32 SubmenuOverlayController::FinalizeShisuDish() {
    if (m_kind != SubmenuKind::Shisu) return 0u;
    u32 score = 0u;
    for (u8 i = 0u; i < m_shisu.count; ++i) {
        score += kShisuBaseToppingScore + static_cast<u32>(m_shisu.toppings[i]) * kShisuToppingMultiplier;
    }
    m_shisu.score = score;
    m_shisu.completed = true;
    return score;
}

// ---------------------------------------------------------------------------
// 5. InoculationMenuController
// ---------------------------------------------------------------------------

::core::i64 InoculationMenuController::QuoteCost(const party::Character& ch) noexcept {
    const ::core::i64 level = std::max<::core::i64>(1, ch.base.level);
    return level * kZennyPerLevel;
}

InoculationOutcome InoculationMenuController::ApplyInoculation(party::PartyRoster& roster, party::Inventory& inventory,
                                                               CharacterId member, u8 type_index,
                                                               u8& member_inoculation_bits) noexcept {
    auto* ch = roster.Find(member);
    if (ch == nullptr || type_index >= kInoculationTypeCount) {
        return InoculationOutcome{.result = InoculationResult::InvalidTarget};
    }
    if (member_inoculation_bits != 0u) {
        return InoculationOutcome{
            .result = InoculationResult::AlreadyInoculated,
            .cost_zenny = QuoteCost(*ch),
            .inoculation_mask = member_inoculation_bits,
        };
    }
    const ::core::i64 cost = QuoteCost(*ch);
    if (inventory.currency < cost) {
        return InoculationOutcome{.result = InoculationResult::InsufficientZenny, .cost_zenny = cost};
    }
    inventory.currency -= cost;
    member_inoculation_bits = static_cast<u8>(1u << type_index);
    if (type_index < ch->affinity.resistance.size() && ch->affinity.resistance[type_index] < kMaxElementResistance) {
        ++ch->affinity.resistance[type_index];
    }
    return InoculationOutcome{
        .result = InoculationResult::Applied,
        .cost_zenny = cost,
        .inoculation_mask = member_inoculation_bits,
    };
}

} // namespace bof3::field
