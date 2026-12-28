#pragma once

// Native C++23 menu subsystem controllers:
// - GeneSpliceMenuController (3-slot dragon gene selection + live splice preview)
// - MasterMenuController (apprenticeship enrollment, inspection, and special rewards)
// - SkillInkMenuController (skill transfer, skill notes, and party swap)
// - SubmenuOverlayController (shop, inn, save, Shisu, and Bate submenus)

#include <bof3/systems/core/catalog_view.hpp>
#include <bof3/systems/field/camp_menu.hpp>
#include <bof3/systems/field/inn_controller.hpp>
#include <bof3/systems/field/shop_controller.hpp>
#include <bof3/systems/party/dragon.hpp>
#include <bof3/systems/party/masters.hpp>
#include <bof3/systems/save/memory_card.hpp>

#include <array>
#include <sdk/contract.hpp>
#include <vector>

namespace bof3::field {

using ::core::Expected;
using ::core::Opt;
using ::core::Span;
using ::core::Str;
using ::core::u32;
using ::core::u8;
using ::core::usize;
// 1. Gene Splicing Menu Helper (interactive 3-slot gene selection + live preview)
class GeneSpliceMenuController {
public:
    void Open(const party::DragonCatalog* catalog, Span<const party::GeneId> unlocked_genes);
    void Close() noexcept { m_open = false; }

    bool ToggleGene(party::GeneId gene);
    void ClearSelection() noexcept;
    [[nodiscard]] party::DragonSpliceResult Preview(Span<const u8> living_other_char_ids = {}) const;
    [[nodiscard]] Opt<party::DragonSpliceResult> Confirm(Span<const u8> living_other_char_ids = {});

    [[nodiscard]] bool IsOpen() const noexcept { return m_open; }
    [[nodiscard]] Span<const party::GeneId> UnlockedGenes() const noexcept { return m_unlocked; }
    [[nodiscard]] const std::array<party::GeneId, party::kDragonMaxGenes>& SelectedGenes() const noexcept {
        return m_selected;
    }
    [[nodiscard]] usize SelectedCount() const noexcept;

private:
    const party::DragonCatalog* m_catalog = nullptr;
    std::vector<party::GeneId> m_unlocked{};
    std::array<party::GeneId, party::kDragonMaxGenes> m_selected{
        party::GeneId::Empty,
        party::GeneId::Empty,
        party::GeneId::Empty,
    };
    bool m_open = false;
};

// 2. Master Apprenticeship Menu Helper
struct MasterStatusView {
    party::MasterId master_id = party::MasterId::Bunyan;
    Str name{};
    party::MasterStatDeltas stat_deltas{};
    u32 levels_under_master = 0u;
    bool special_reward_ready = false;
    party::MasterSpecialRewardKind special_reward = party::MasterSpecialRewardKind::None;
};

class MasterMenuController {
public:
    void Open(const party::MasterRoster* roster, party::MasterId active_master);
    void Close() noexcept { m_open = false; }

    bool EnrollMember(party::PartyRoster& roster, CharacterId member) const;
    bool QuitMaster(party::PartyRoster& roster, CharacterId member) const;
    [[nodiscard]] MasterStatusView InspectMember(const party::PartyRoster& roster, CharacterId member) const;
    bool ClaimSpecialReward(party::PartyRoster& roster, CharacterId member, party::Inventory* inventory,
                            u32* out_formation_flags = nullptr) const;

    [[nodiscard]] bool IsOpen() const noexcept { return m_open; }
    [[nodiscard]] party::MasterId ActiveMaster() const noexcept { return m_active_master; }

private:
    const party::MasterRoster* m_roster = nullptr;
    party::MasterId m_active_master = party::MasterId::Bunyan;
    bool m_open = false;
};

// 3. Skill Ink / Skill Notes & Party Swap Helper
class SkillInkMenuController {
public:
    void Open(bool free_skill_ink = false) noexcept;
    void Close() noexcept { m_open = false; }

    bool TransferSkill(party::PartyRoster& roster, party::Inventory& inventory, CharacterId donor,
                       CharacterId recipient, u32 skill_id) const;
    bool SwapPartySlots(party::PartyRoster& roster, usize slot_a, usize slot_b) const;

    [[nodiscard]] bool IsOpen() const noexcept { return m_open; }
    [[nodiscard]] bool FreeSkillInk() const noexcept { return m_free_skill_ink; }

private:
    bool m_open = false;
    bool m_free_skill_ink = false;
};

// 4. Shisu (Sushi Topping), Bate (Contest Equipment), and Unified Shop/Inn/Save Submenu Helper
enum class SubmenuKind : u8 {
    None = 0,
    Shop = 1,
    Inn = 2,
    Save = 3,
    Shisu = 4,
    Bate = 5,
};

struct ShisuDishState {
    std::array<u8, 4> toppings{0u, 0u, 0u, 0u};
    u8 count = 0u;
    u32 score = 0u;
    bool completed = false;
};

class SubmenuOverlayController {
public:
    void OpenShop(u32 store_index, const GameContent& content, const menu::ShopConfig& cfg = {});
    void OpenInn(const menu::InnOffer& offer);
    void OpenSave(save::MemoryCardPort port = save::MemoryCardPort::Port1);
    void OpenShisu() noexcept;
    void OpenBate(u32 contestant_id = 0u) noexcept;
    void Close() noexcept { m_kind = SubmenuKind::None; }

    // Save submenu actions
    Expected<u32, save::MemoryCardError> SaveToSlot(u32 slot_1_based, const save::RetailSaveData& data);
    Expected<save::DecodedPs1SaveBlock, save::MemoryCardError> LoadFromSlot(u32 slot_1_based) const;

    // Shisu topping minigame actions
    bool AddShisuTopping(u8 topping_id);
    u32 FinalizeShisuDish();

    // Bate contest screen actions
    void SelectBateEquipmentSlot(menu::EquipSlot slot) noexcept { m_bate_slot = slot; }

    [[nodiscard]] SubmenuKind ActiveKind() const noexcept { return m_kind; }
    [[nodiscard]] menu::ShopController& Shop() noexcept { return m_shop; }
    [[nodiscard]] menu::InnController& Inn() noexcept { return m_inn; }
    [[nodiscard]] save::MemoryCardBrowser& SaveBrowser() noexcept { return m_save_browser; }
    [[nodiscard]] const ShisuDishState& ShisuState() const noexcept { return m_shisu; }
    [[nodiscard]] u32 BateContestant() const noexcept { return m_bate_contestant; }
    [[nodiscard]] menu::EquipSlot BateEquipSlot() const noexcept { return m_bate_slot; }

private:
    SubmenuKind m_kind = SubmenuKind::None;
    menu::ShopController m_shop{};
    menu::InnController m_inn{};
    save::MemoryCardBrowser m_save_browser{};
    ShisuDishState m_shisu{};
    u32 m_bate_contestant = 0u;
    menu::EquipSlot m_bate_slot = menu::EquipSlot::Weapon;
};

// 5. Retail Inoculation Clinic helper (menu_inoculation.c: 8 elemental/status types, cost = level * 10Z).
enum class InoculationResult : u8 {
    Applied = 0,
    AlreadyInoculated = 1,
    InsufficientZenny = 2,
    InvalidTarget = 3,
};

struct InoculationOutcome {
    InoculationResult result = InoculationResult::InvalidTarget;
    ::core::i64 cost_zenny = 0;
    u8 inoculation_mask = 0u;
};

class InoculationMenuController {
public:
    static constexpr u8 kInoculationTypeCount = 8u;
    static constexpr ::core::i64 kZennyPerLevel = 10;

    [[nodiscard]] static ::core::i64 QuoteCost(const party::Character& ch) noexcept;
    [[nodiscard]] static InoculationOutcome ApplyInoculation(party::PartyRoster& roster, party::Inventory& inventory,
                                                             CharacterId member, u8 type_index,
                                                             u8& member_inoculation_bits) noexcept;
};

} // namespace bof3::field
