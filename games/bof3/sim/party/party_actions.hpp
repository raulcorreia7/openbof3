#pragma once

// Typed GameAction command layer for all party, roster, inventory, equipment,
// economy, shop, master, dragon gene, progression, and camp mutations.
// Every mutation exposes read-only Query() const -> ActionValidation and
// guarded Execute() -> ActionDelta backed by PrototypeCatalog and RuleEngine.

#include <bof3/data/prototype_schema.hpp>
#include <bof3/sim/party/party_state.hpp>
#include <bof3/sim/rules/rule_engine.hpp>
#include <engine/core/scalars.hpp>
#include <engine/core/strings.hpp>

#include <variant>
#include <vector>

namespace bof3::sim_party {

enum class ActionRejectReason : u8 {
    None = 0u,
    MissingContext,
    InvalidCharacter,
    InvalidSlot,
    InvalidItem,
    InvalidQuantity,
    InvalidMaster,
    InvalidGene,
    InvalidShop,
    InvalidFormation,
    PartyFull,
    PartyEmpty,
    MemberAlreadyActive,
    MemberNotActive,
    MemberLocked,
    InsufficientFunds,
    InsufficientStock,
    StackLimitReached,
    InventoryFull,
    NotEquippable,
    Unsellable,
    AlreadyUnlocked,
    NotEnrolled,
    CampRestBlocked,
    ZennyClamped,
};

struct ActionValidation {
    bool allowed = false;
    ActionRejectReason reason = ActionRejectReason::None;
    i64 projected_zenny_delta = 0;
    i64 projected_item_delta = 0;
    i64 projected_levels_gained = 0;
    Str detail{};
};

struct ActionDelta {
    bool executed = false;
    ActionRejectReason reject_reason = ActionRejectReason::None;
    i64 zenny_delta = 0;
    i64 item_count_delta = 0;
    i64 exp_delta = 0;
    i64 levels_gained = 0;
    u32 affected_character_id = 0u;
    u32 affected_item_id = 0u;
    u32 affected_master_id = 0u;
    u32 affected_gene_id = 0u;
    bool party_order_changed = false;
    bool clamped = false;
    bool requests_party_swap = false;
    std::vector<u32> learned_abilities{};
};

struct PartyActionContext {
    PartySimulationState* state = nullptr;
    const data::PrototypeCatalog* catalog = nullptr;
    const sim_rules::RuleEngine* rules = nullptr;
};

struct JoinPartyPayload {
    u32 character_id = 0u;
};

struct AddPartyMemberPayload {
    u32 character_id = 0u;
    bool lock_member = true;
};

struct RemovePartyMemberPayload {
    u32 character_id = 0u;
};

struct SwapPartyOrderPayload {
    usize first_slot = 0u;
    usize second_slot = 0u;
    bool swap_battle_order = false;
};

struct SwapWithStandbyPayload {
    usize active_slot = 0u;
    u32 standby_character_id = 0u;
};

struct SetFormationPayload {
    u8 formation = 0u;
};

struct AddItemPayload {
    ItemCategory category = ItemCategory::Item;
    u32 item_id = 0u;
    i64 count = 1;
};

struct RemoveItemPayload {
    ItemCategory category = ItemCategory::Item;
    u32 item_id = 0u;
    i64 count = 1;
};

struct UseItemPayload {
    u32 character_slot;
    u32 item_id;
};

struct EquipItemPayload {
    u32 character_slot = 0u;
    u32 equip_slot = 0u;
    ItemCategory category = ItemCategory::Weapon;
    u32 item_id = 0u;
};

struct UnequipItemPayload {
    u32 character_slot = 0u;
    u32 equip_slot = 0u;
};

struct AddZennyPayload {
    i64 amount = 0;
    bool skip_earned = false;
};

struct SpendZennyPayload {
    i64 amount = 0;
};

struct ShopBuyPayload {
    u32 shop_id = 0u;
    ItemCategory category = ItemCategory::Item;
    u32 item_id = 0u;
    i64 count = 1;
    i64 override_base_price = -1; // >= 0 overrides catalog lookup for synthetic tests
    bool auto_equip = false;
    u32 equip_character_slot = 0u;
    u32 equip_slot = 0u;
};

struct ShopSellPayload {
    ItemCategory category = ItemCategory::Item;
    u32 item_id = 0u;
    i64 count = 1;
    bool is_antique_shop = false;
    i64 override_base_price = -1; // >= 0 overrides catalog lookup for synthetic tests
};

struct EnrollMasterPayload {
    u32 character_slot = 0u;
    u32 master_id = 0u;
};

struct QuitMasterPayload {
    u32 character_slot = 0u;
};

struct ClaimMasterLessonsPayload {
    u32 character_slot = 0u;
    u32 master_id = 0u;
    bool teach_all_available = false;
};

struct GrantExpPayload {
    u32 character_slot = 0u;
    i64 exp_gain = 0;
    Span<const sim_rules::LevelGrowthEntry> override_growth{};
};

struct UnlockDragonGenePayload {
    u32 gene_id = 0u;
    Opt<u32> combo_slot{};
    u8 combo_value = 0u;
};

struct CampRestPayload {
    bool is_inn = false;
    bool desert_camp = false;
    bool enforce_camp_once_flag = false;
};

using ActionPayload =
    std::variant<JoinPartyPayload, AddPartyMemberPayload, RemovePartyMemberPayload, SwapPartyOrderPayload,
                 SwapWithStandbyPayload, SetFormationPayload, AddItemPayload, RemoveItemPayload, UseItemPayload,
                 EquipItemPayload, UnequipItemPayload, AddZennyPayload, SpendZennyPayload, ShopBuyPayload,
                 ShopSellPayload, EnrollMasterPayload, QuitMasterPayload, ClaimMasterLessonsPayload, GrantExpPayload,
                 UnlockDragonGenePayload, CampRestPayload>;

class GameAction {
public:
    GameAction(PartyActionContext ctx, ActionPayload payload) noexcept : m_ctx(ctx), m_payload(std::move(payload)) {}

    // Read-only validation: inspects preconditions and projections with zero state mutation.
    [[nodiscard]] ActionValidation Query() const;

    // Applies the mutation only when Query() allows it (except retail clamp-on-overflow semantics).
    [[nodiscard]] ActionDelta Execute();

    [[nodiscard]] const ActionPayload& Payload() const noexcept { return m_payload; }

private:
    PartyActionContext m_ctx{};
    ActionPayload m_payload{};
};

} // namespace bof3::sim_party
