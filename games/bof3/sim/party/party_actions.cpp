#include <bof3/sim/party/party_actions.hpp>

#include <algorithm>
#include <limits>
#include <type_traits>

namespace bof3::sim_party {
namespace {

constexpr u32 kLastArmorSlot = 3u;
constexpr u8 kSkillPanel = 3u;
constexpr u32 kFullParty = 3u;
constexpr u8 kFirstTrioFormation = 3u;
constexpr i64 kMasterLessonLevels = 3;
constexpr u8 kBaisFormation = 1u << 3u;
constexpr u8 kLeeFormation = 1u << 4u;
constexpr u8 kWynnFormation = 1u << 5u;
constexpr u32 kMasterBitsPerByte = std::numeric_limits<u8>::digits;
constexpr u32 kMasterBais = 11u;
constexpr u32 kMasterLang = 12u;
constexpr u32 kMasterLee = 13u;
constexpr u32 kMasterWynn = 14u;
constexpr u32 kMasterFahl = 4u;
constexpr u8 kFahlStreakLimit = 30u;

[[nodiscard]] constexpr i64 SatMul(i64 a, i64 b) noexcept {
    if (a == 0 || b == 0) return 0;
    const __int128 prod = static_cast<__int128>(a) * static_cast<__int128>(b);
    if (prod > std::numeric_limits<i64>::max()) return std::numeric_limits<i64>::max();
    if (prod < std::numeric_limits<i64>::min()) return std::numeric_limits<i64>::min();
    return static_cast<i64>(prod);
}

[[nodiscard]] constexpr i64 SatAdd(i64 a, i64 b) noexcept {
    if (b > 0 && a > std::numeric_limits<i64>::max() - b) return std::numeric_limits<i64>::max();
    if (b < 0 && a < std::numeric_limits<i64>::min() - b) return std::numeric_limits<i64>::min();
    return a + b;
}

[[nodiscard]] ItemCategory CategoryForEquipSlot(u32 equip_slot) noexcept {
    if (equip_slot == 0u) return ItemCategory::Weapon;
    if (equip_slot <= kLastArmorSlot) return ItemCategory::Armor;
    return ItemCategory::Accessory;
}

[[nodiscard]] const data::MasterPrototype* FindMasterProto(const data::PrototypeCatalog* catalog,
                                                           u32 master_id) noexcept {
    if (catalog == nullptr) return nullptr;
    for (const auto& m : catalog->Masters().All()) {
        if (m.active && m.retail_index == master_id) return &m;
    }
    return nullptr;
}

[[nodiscard]] const data::ShopPrototype* FindShopProto(const data::PrototypeCatalog* catalog, u32 shop_id) noexcept {
    if (catalog == nullptr) return nullptr;
    for (const auto& s : catalog->Shops().All()) {
        if (s.active && s.retail_index == shop_id) return &s;
    }
    return nullptr;
}

[[nodiscard]] const data::CharacterPrototype* FindCharProto(const data::PrototypeCatalog* catalog,
                                                            u32 char_slot) noexcept {
    if (catalog == nullptr) return nullptr;
    for (const auto& c : catalog->Characters().All()) {
        if (c.active && ResolveCharacterSlot(c.retail_index) == char_slot) return &c;
    }
    return nullptr;
}

[[nodiscard]] u8 LookupAbilityGroup(const data::PrototypeCatalog* catalog, u32 ability_id) noexcept {
    if (catalog == nullptr) return kSkillPanel; // default skill panel
    for (const auto& ab : catalog->Abilities().All()) {
        if (ab.active && ab.retail_index == ability_id) return static_cast<u8>(ab.type & kSkillPanel);
    }
    return kSkillPanel;
}

[[nodiscard]] bool AddAbilityToCharacter(CharacterRecord& rec, u32 ability_id, const data::PrototypeCatalog* catalog,
                                         const PartyLimits& limits) {
    if (ability_id == 0u) return false;
    const u8 group = LookupAbilityGroup(catalog, ability_id);
    std::vector<u32>* target = nullptr;
    switch (group) {
    case 0u:
        target = &rec.abilities.healing;
        break;
    case 1u:
        target = &rec.abilities.assist;
        break;
    case 2u:
        target = &rec.abilities.attack;
        break;
    default:
        target = &rec.abilities.skill;
        break;
    }
    if (limits.max_ability_per_group > 0u && target->size() >= limits.max_ability_per_group) return false;
    target->push_back(ability_id);
    return true;
}

void SetMasterBit(std::array<u8, kRetailMasterFlagBytes>& bits, u32 master_id) noexcept {
    const u32 byte_idx = master_id / kMasterBitsPerByte;
    if (byte_idx < bits.size()) bits[byte_idx] |= static_cast<u8>(1u << (master_id % kMasterBitsPerByte));
}

[[nodiscard]] bool TestMasterBit(const std::array<u8, kRetailMasterFlagBytes>& bits, u32 master_id) noexcept {
    const u32 byte_idx = master_id / kMasterBitsPerByte;
    if (byte_idx >= bits.size()) return false;
    return ((static_cast<u32>(bits[byte_idx]) >> (master_id % kMasterBitsPerByte)) & 1u) != 0u;
}

[[nodiscard]] ActionValidation Reject(ActionRejectReason reason, Str detail = {}) {
    return ActionValidation{.allowed = false, .reason = reason, .detail = std::move(detail)};
}

[[nodiscard]] bool TryAddInventoryStack(PartySimulationState& state, ItemCategory category, u32 item_id, i64 count,
                                        bool& out_clamped, i64& out_added) {
    out_clamped = false;
    out_added = 0;
    if (item_id == 0u || count <= 0) return false;
    if (category == ItemCategory::Vital) {
        if (state.HasVitalItem(item_id)) return true;
        if (state.limits.max_vital_slots > 0u && state.inventory.vital_items.size() >= state.limits.max_vital_slots) {
            return false;
        }
        state.inventory.vital_items.push_back(item_id);
        out_added = 1;
        return true;
    }
    const auto cat_idx = static_cast<usize>(category);
    auto& slots = state.inventory.categories[cat_idx];
    const i64 stack_cap = state.limits.max_item_stack;

    for (auto& slot : slots) {
        if (slot.item_id == item_id) {
            if (stack_cap > 0 && SatAdd(slot.count, count) > stack_cap) {
                out_added = std::max<i64>(0, stack_cap - slot.count);
                slot.count = stack_cap;
                out_clamped = true;
                return false;
            }
            const i64 next = SatAdd(slot.count, count);
            out_added = next - slot.count;
            slot.count = next;
            return true;
        }
    }

    // Reuse first empty slot if any, else append within slot limit.
    for (auto& slot : slots) {
        if (slot.item_id == 0u || slot.count <= 0) {
            const i64 stored = (stack_cap > 0 && count > stack_cap) ? stack_cap : count;
            out_clamped = stored < count;
            slot.item_id = item_id;
            slot.count = stored;
            out_added = stored;
            return true;
        }
    }

    if (state.limits.max_inventory_slots > 0u && slots.size() >= state.limits.max_inventory_slots) {
        return false;
    }
    const i64 stored = (stack_cap > 0 && count > stack_cap) ? stack_cap : count;
    out_clamped = stored < count;
    slots.push_back(InventoryStack{.item_id = item_id, .count = stored});
    out_added = stored;
    return true;
}

[[nodiscard]] bool TryRemoveInventoryStack(PartySimulationState& state, ItemCategory category, u32 item_id, i64 count) {
    if (item_id == 0u || count <= 0) return false;
    if (category == ItemCategory::Vital) {
        const auto it = std::ranges::find(state.inventory.vital_items, item_id);
        if (it == state.inventory.vital_items.end()) return false;
        state.inventory.vital_items.erase(it);
        return true;
    }
    const auto cat_idx = static_cast<usize>(category);
    auto& slots = state.inventory.categories[cat_idx];
    for (auto& slot : slots) {
        if (slot.item_id == item_id) {
            if (slot.count < count) return false;
            slot.count -= count;
            if (slot.count == 0) slot.item_id = 0u;
            return true;
        }
    }
    return false;
}

[[nodiscard]] std::vector<sim_rules::LevelGrowthEntry>
BuildGrowthTable(const data::CharacterPrototype* char_proto, Span<const sim_rules::LevelGrowthEntry> override_growth) {
    if (!override_growth.empty()) {
        return {override_growth.begin(), override_growth.end()};
    }
    std::vector<sim_rules::LevelGrowthEntry> table;
    if (char_proto == nullptr) return table;
    table.reserve(char_proto->growth.size());
    for (const auto& row : char_proto->growth) {
        sim_rules::LevelGrowthEntry entry{};
        entry.exp_to_next = row.exp_step;
        entry.hp = row.hp;
        entry.ap = row.ap;
        entry.power = row.power;
        entry.defense = row.defense;
        entry.agility = row.agility;
        entry.intelligence = row.intelligence;
        if (!row.learned_abilities.empty()) entry.ability = row.learned_abilities[0u];
        if (row.learned_abilities.size() >= 2u) entry.extra_ability = row.learned_abilities[1u];
        table.push_back(entry);
    }
    return table;
}

[[nodiscard]] i64 EvalBuyUnitPrice(const PartyActionContext& ctx, i64 base_price, u32 discount_pct,
                                   ItemCategory category, u32 item_id) {
    if (ctx.rules != nullptr) {
        return ctx.rules->EvaluateShopBuyPrice(base_price, discount_pct, static_cast<u32>(category), item_id);
    }
    return sim_rules::ComputeShopBuyPrice(base_price, discount_pct, ctx.state->limits.rules);
}

[[nodiscard]] i64 EvalSellUnitPrice(const PartyActionContext& ctx, i64 base_price, ItemCategory category, u32 item_id,
                                    bool is_antique) {
    if (ctx.rules != nullptr) {
        return ctx.rules->EvaluateShopSellPrice(base_price, static_cast<u32>(category), item_id, is_antique);
    }
    return sim_rules::ComputeShopSellPrice(base_price, static_cast<u32>(category), item_id, is_antique,
                                           ctx.state->limits.rules);
}

[[nodiscard]] ActionValidation QueryPayload(const PartyActionContext& ctx, const JoinPartyPayload& p) {
    const auto& state = *ctx.state;
    const auto* rec = state.FindCharacterById(p.character_id);
    if (rec == nullptr) return Reject(ActionRejectReason::InvalidCharacter, "unknown character id");
    if (std::ranges::contains(state.field_order, p.character_id)) {
        return Reject(ActionRejectReason::MemberAlreadyActive, "character already in active party");
    }
    if (state.limits.max_active_party > 0u && state.field_order.size() >= state.limits.max_active_party) {
        return Reject(ActionRejectReason::PartyFull, "active party is full");
    }
    return ActionValidation{.allowed = true};
}

[[nodiscard]] ActionValidation QueryPayload(const PartyActionContext& ctx, const AddPartyMemberPayload& p) {
    const auto& state = *ctx.state;
    if (state.FindCharacterById(p.character_id) == nullptr) {
        return Reject(ActionRejectReason::InvalidCharacter, "unknown character id");
    }
    if (std::ranges::contains(state.field_order, p.character_id)) {
        return Reject(ActionRejectReason::MemberAlreadyActive, "character already in active party");
    }
    if (state.limits.max_active_party == 0u || state.field_order.size() < state.limits.max_active_party) {
        return ActionValidation{.allowed = true};
    }
    // Check if an unlocked replaceable slot exists in both field and battle order.
    for (const u32 cid : state.field_order) {
        const auto* rec = state.FindCharacterById(cid);
        if (rec != nullptr && (rec->party_flags & kPartyFlagLocked) == 0u &&
            std::ranges::contains(state.battle_order, cid)) {
            return ActionValidation{.allowed = true};
        }
    }
    return Reject(ActionRejectReason::PartyFull, "all active members are locked");
}

[[nodiscard]] ActionValidation QueryPayload(const PartyActionContext& ctx, const RemovePartyMemberPayload& p) {
    const auto& state = *ctx.state;
    if (state.field_order.empty()) return Reject(ActionRejectReason::PartyEmpty, "party is empty");
    if (!std::ranges::contains(state.field_order, p.character_id) ||
        !std::ranges::contains(state.battle_order, p.character_id)) {
        return Reject(ActionRejectReason::MemberNotActive, "character is not active");
    }
    return ActionValidation{.allowed = true};
}

[[nodiscard]] ActionValidation QueryPayload(const PartyActionContext& ctx, const SwapPartyOrderPayload& p) {
    const auto& order = p.swap_battle_order ? ctx.state->battle_order : ctx.state->field_order;
    if (p.first_slot >= order.size() || p.second_slot >= order.size()) {
        return Reject(ActionRejectReason::InvalidSlot, "party slot out of range");
    }
    return ActionValidation{.allowed = true};
}

[[nodiscard]] ActionValidation QueryPayload(const PartyActionContext& ctx, const SwapWithStandbyPayload& p) {
    const auto& state = *ctx.state;
    if (p.active_slot >= state.field_order.size()) {
        return Reject(ActionRejectReason::InvalidSlot, "active slot out of range");
    }
    const auto* outgoing = state.FindCharacterById(state.field_order[p.active_slot]);
    if (outgoing != nullptr && (outgoing->party_flags & kPartyFlagLocked) != 0u) {
        return Reject(ActionRejectReason::MemberLocked, "active member is locked");
    }
    const auto* incoming = state.FindCharacterById(p.standby_character_id);
    if (incoming == nullptr || (incoming->party_flags & kPartyFlagJoined) == 0u) {
        return Reject(ActionRejectReason::InvalidCharacter, "standby member not joined");
    }
    if (std::ranges::contains(state.field_order, p.standby_character_id)) {
        return Reject(ActionRejectReason::MemberAlreadyActive, "member already active");
    }
    return ActionValidation{.allowed = true};
}

[[nodiscard]] ActionValidation QueryPayload(const PartyActionContext& ctx, const SetFormationPayload& p) {
    const auto& state = *ctx.state;
    if (p.formation > kMaxFormationIndex) return Reject(ActionRejectReason::InvalidFormation, "formation > 9");
    if (state.limits.IsClassic()) {
        const usize n = state.field_order.size();
        if (n <= 1u && p.formation != 0u) {
            return Reject(ActionRejectReason::InvalidFormation, "solo party requires formation 0");
        }
        if (n == 2u && p.formation >= kFirstTrioFormation) {
            return Reject(ActionRejectReason::InvalidFormation, "two-member party requires formation < 3");
        }
    }
    return ActionValidation{.allowed = true};
}

[[nodiscard]] ActionValidation QueryPayload(const PartyActionContext& ctx, const AddItemPayload& p) {
    const auto& state = *ctx.state;
    if (p.item_id == 0u) return Reject(ActionRejectReason::InvalidItem, "item id 0 is empty");
    if (p.count <= 0) return Reject(ActionRejectReason::InvalidQuantity, "count must be positive");
    if (p.category == ItemCategory::Vital) {
        if (state.HasVitalItem(p.item_id)) return ActionValidation{.allowed = true, .projected_item_delta = 0};
        if (state.limits.max_vital_slots > 0u && state.inventory.vital_items.size() >= state.limits.max_vital_slots) {
            return Reject(ActionRejectReason::InventoryFull, "vital item slots full");
        }
        return ActionValidation{.allowed = true, .projected_item_delta = 1};
    }
    const auto cat_idx = static_cast<usize>(p.category);
    const auto& slots = state.inventory.categories[cat_idx];
    const i64 cap = state.limits.max_item_stack;
    bool has_empty = false;
    for (const auto& s : slots) {
        if (s.item_id == p.item_id) {
            if (cap > 0 && SatAdd(s.count, p.count) > cap) {
                return Reject(ActionRejectReason::StackLimitReached, "stack cap reached");
            }
            return ActionValidation{.allowed = true, .projected_item_delta = p.count};
        }
        if (s.item_id == 0u || s.count <= 0) has_empty = true;
    }
    if (!has_empty && state.limits.max_inventory_slots > 0u && slots.size() >= state.limits.max_inventory_slots) {
        return Reject(ActionRejectReason::InventoryFull, "inventory category full");
    }
    const i64 projected = (cap > 0 && p.count > cap) ? cap : p.count;
    return ActionValidation{.allowed = true, .projected_item_delta = projected};
}

[[nodiscard]] ActionValidation QueryPayload(const PartyActionContext& ctx, const RemoveItemPayload& p) {
    const auto& state = *ctx.state;
    if (p.item_id == 0u) return Reject(ActionRejectReason::InvalidItem, "item id 0 is empty");
    if (p.count <= 0) return Reject(ActionRejectReason::InvalidQuantity, "count must be positive");
    if (p.category == ItemCategory::Vital) {
        if (!state.HasVitalItem(p.item_id)) {
            return Reject(ActionRejectReason::InsufficientStock, "vital item not in inventory");
        }
        return ActionValidation{.allowed = true, .projected_item_delta = -1};
    }
    if (CountInventoryItem(state.inventory, p.category, p.item_id) < p.count) {
        return Reject(ActionRejectReason::InsufficientStock, "not enough items in inventory");
    }
    return ActionValidation{.allowed = true, .projected_item_delta = -p.count};
}

sim_rules::ItemRecovery Recovery(const CharacterRecord& member, u32 item) {
    return sim_rules::ResolveRecovery(
        item, {member.hp, member.ap, member.derived_stats.max_hp, member.derived_stats.max_ap, member.status});
}

[[nodiscard]] ActionValidation QueryPayload(const PartyActionContext& ctx, const UseItemPayload& p) {
    const auto* member = ctx.state->FindCharacterBySlot(p.character_slot);
    if (!member) return Reject(ActionRejectReason::InvalidCharacter, "unknown party member");
    if (!Recovery(*member, p.item_id).Effective()) return Reject(ActionRejectReason::InvalidItem, "item has no effect");
    return QueryPayload(ctx, RemoveItemPayload{.item_id = p.item_id});
}

[[nodiscard]] ActionValidation QueryPayload(const PartyActionContext& ctx, const EquipItemPayload& p) {
    const auto& state = *ctx.state;
    if (state.FindCharacterBySlot(p.character_slot) == nullptr) {
        return Reject(ActionRejectReason::InvalidCharacter, "unknown character slot");
    }
    if (p.category != CategoryForEquipSlot(p.equip_slot)) {
        return Reject(ActionRejectReason::InvalidSlot, "item category mismatches equip slot");
    }
    if (!CanEquipItem(p.character_slot, p.equip_slot, p.category, p.item_id, ctx.catalog, state.limits)) {
        return Reject(ActionRejectReason::NotEquippable, "character cannot equip item in slot");
    }
    if (CountInventoryItem(state.inventory, p.category, p.item_id) < 1) {
        return Reject(ActionRejectReason::InsufficientStock, "item not in inventory");
    }
    return ActionValidation{.allowed = true, .projected_item_delta = -1};
}

[[nodiscard]] ActionValidation QueryPayload(const PartyActionContext& ctx, const UnequipItemPayload& p) {
    const auto& state = *ctx.state;
    const auto* rec = state.FindCharacterBySlot(p.character_slot);
    if (rec == nullptr) return Reject(ActionRejectReason::InvalidCharacter, "unknown character slot");
    const u32 worn = rec->equip.GetSlot(p.equip_slot);
    if (worn == 0u) return Reject(ActionRejectReason::InvalidSlot, "slot already empty");
    const AddItemPayload return_check{.category = CategoryForEquipSlot(p.equip_slot), .item_id = worn, .count = 1};
    return QueryPayload(ctx, return_check);
}

[[nodiscard]] ActionValidation QueryPayload(const PartyActionContext& ctx, const AddZennyPayload& p) {
    const auto& state = *ctx.state;
    const auto res = sim_rules::ApplyZennyAdd(state.zenny, p.amount, state.limits.rules);
    if (!res.succeeded) {
        return ActionValidation{
            .allowed = false,
            .reason = ActionRejectReason::ZennyClamped,
            .projected_zenny_delta = res.zenny - state.zenny,
            .detail = "zenny cap exceeded",
        };
    }
    return ActionValidation{.allowed = true, .projected_zenny_delta = res.zenny - state.zenny};
}

[[nodiscard]] ActionValidation QueryPayload(const PartyActionContext& ctx, const SpendZennyPayload& p) {
    const auto& state = *ctx.state;
    const auto res = sim_rules::TrySpendZenny(state.zenny, p.amount);
    if (!res.succeeded) return Reject(ActionRejectReason::InsufficientFunds, "insufficient zenny");
    return ActionValidation{.allowed = true, .projected_zenny_delta = -p.amount};
}

[[nodiscard]] ActionValidation QueryPayload(const PartyActionContext& ctx, const ShopBuyPayload& p) {
    const auto& state = *ctx.state;
    if (p.item_id == 0u || p.category == ItemCategory::Vital) {
        return Reject(ActionRejectReason::InvalidItem, "invalid buy item");
    }
    if (p.count <= 0) return Reject(ActionRejectReason::InvalidQuantity, "buy count must be positive");
    if (const auto* shop = FindShopProto(ctx.catalog, p.shop_id)) {
        const bool in_stock = std::ranges::any_of(shop->stock, [&](const data::ShopStockEntry& e) {
            return e.category == static_cast<u32>(p.category) && e.item_index == p.item_id;
        });
        if (!in_stock) return Reject(ActionRejectReason::InvalidShop, "item not stocked in shop");
    }

    const i64 base_price =
        p.override_base_price >= 0 ? p.override_base_price : LookupItemBasePrice(p.category, p.item_id, ctx.catalog);
    const u32 discount_pct = state.ComputeActiveShopDiscountPercent(p.shop_id);
    const i64 unit_price = EvalBuyUnitPrice(ctx, base_price, discount_pct, p.category, p.item_id);
    const i64 total_cost = SatMul(unit_price, p.count);
    if (state.zenny < total_cost) {
        return Reject(ActionRejectReason::InsufficientFunds, "not enough zenny for purchase");
    }

    ActionValidation inv_val =
        QueryPayload(ctx, AddItemPayload{.category = p.category, .item_id = p.item_id, .count = p.count});
    if (!inv_val.allowed) return inv_val;

    if (p.auto_equip) {
        if (IsFishingGear(p.category, p.item_id, ctx.catalog)) {
            return Reject(ActionRejectReason::NotEquippable, "fishing gear cannot auto-equip in shop");
        }
        if (state.FindCharacterBySlot(p.equip_character_slot) == nullptr) {
            return Reject(ActionRejectReason::InvalidCharacter, "invalid auto-equip character");
        }
        if (!CanEquipItem(p.equip_character_slot, p.equip_slot, p.category, p.item_id, ctx.catalog, state.limits)) {
            return Reject(ActionRejectReason::NotEquippable, "character cannot equip bought item");
        }
    }

    return ActionValidation{
        .allowed = true,
        .projected_zenny_delta = -total_cost,
        .projected_item_delta = p.count,
    };
}

[[nodiscard]] ActionValidation QueryPayload(const PartyActionContext& ctx, const ShopSellPayload& p) {
    const auto& state = *ctx.state;
    if (p.item_id == 0u || p.category == ItemCategory::Vital) {
        return Reject(ActionRejectReason::InvalidItem, "invalid sell item");
    }
    if (p.count <= 0) return Reject(ActionRejectReason::InvalidQuantity, "sell count must be positive");
    if (!IsItemSellable(p.category, p.item_id, ctx.catalog)) {
        return Reject(ActionRejectReason::Unsellable, "item cannot be sold");
    }
    if (CountInventoryItem(state.inventory, p.category, p.item_id) < p.count) {
        return Reject(ActionRejectReason::InsufficientStock, "not enough items to sell");
    }
    const i64 base_price =
        p.override_base_price >= 0 ? p.override_base_price : LookupItemBasePrice(p.category, p.item_id, ctx.catalog);
    const i64 unit_price = EvalSellUnitPrice(ctx, base_price, p.category, p.item_id, p.is_antique_shop);
    const i64 proceeds = SatMul(unit_price, p.count);
    const auto zenny_res = sim_rules::ApplyZennyAdd(state.zenny, proceeds, state.limits.rules);
    return ActionValidation{
        .allowed = true,
        .projected_zenny_delta = zenny_res.zenny - state.zenny,
        .projected_item_delta = -p.count,
    };
}

[[nodiscard]] ActionValidation QueryPayload(const PartyActionContext& ctx, const EnrollMasterPayload& p) {
    const auto& state = *ctx.state;
    if (state.FindCharacterBySlot(p.character_slot) == nullptr) {
        return Reject(ActionRejectReason::InvalidCharacter, "unknown character slot");
    }
    if (state.limits.IsClassic() && p.master_id >= kRetailMasterCount) {
        return Reject(ActionRejectReason::InvalidMaster, "master id out of retail range");
    }
    if (ctx.catalog != nullptr && !ctx.catalog->Masters().All().empty() &&
        FindMasterProto(ctx.catalog, p.master_id) == nullptr) {
        return Reject(ActionRejectReason::InvalidMaster, "master id not in catalog");
    }
    return ActionValidation{.allowed = true};
}

[[nodiscard]] ActionValidation QueryPayload(const PartyActionContext& ctx, const QuitMasterPayload& p) {
    const auto* rec = ctx.state->FindCharacterBySlot(p.character_slot);
    if (rec == nullptr) return Reject(ActionRejectReason::InvalidCharacter, "unknown character slot");
    if (rec->master_id == kNoMaster) return Reject(ActionRejectReason::NotEnrolled, "character has no master");
    return ActionValidation{.allowed = true};
}

[[nodiscard]] ActionValidation QueryPayload(const PartyActionContext& ctx, const ClaimMasterLessonsPayload& p) {
    const auto* rec = ctx.state->FindCharacterBySlot(p.character_slot);
    if (rec == nullptr) return Reject(ActionRejectReason::InvalidCharacter, "unknown character slot");
    if (rec->master_id != p.master_id) {
        return Reject(ActionRejectReason::NotEnrolled, "character is not apprenticed to master");
    }
    return ActionValidation{.allowed = true};
}

[[nodiscard]] ActionValidation QueryPayload(const PartyActionContext& ctx, const GrantExpPayload& p) {
    const auto* rec = ctx.state->FindCharacterBySlot(p.character_slot);
    if (rec == nullptr) return Reject(ActionRejectReason::InvalidCharacter, "unknown character slot");
    if (p.exp_gain < 0) return Reject(ActionRejectReason::InvalidQuantity, "negative exp gain");

    const i64 next_exp = sim_rules::ApplyExpGain(rec->exp, p.exp_gain, ctx.state->limits.rules);
    const auto growth = BuildGrowthTable(FindCharProto(ctx.catalog, p.character_slot), p.override_growth);
    i64 projected_levels = 0;
    if (!growth.empty()) {
        sim_rules::CharacterProgressionState prog{
            .level = rec->level,
            .exp = next_exp,
            .base_max_hp = rec->base_stats.max_hp,
            .base_max_ap = rec->base_stats.max_ap,
            .base_power = rec->base_stats.power,
            .base_defense = rec->base_stats.defense,
            .base_agility = rec->base_stats.agility,
            .base_intelligence = rec->base_stats.intelligence,
            .master_mods = rec->master_mods,
        };
        const auto outcome = ctx.rules != nullptr
                                 ? ctx.rules->EvaluateLevelUps(prog, growth)
                                 : sim_rules::ApplyCharacterLevelUps(prog, growth, ctx.state->limits.rules);
        projected_levels = outcome.levels_gained;
    }
    return ActionValidation{.allowed = true, .projected_levels_gained = projected_levels};
}

[[nodiscard]] ActionValidation QueryPayload(const PartyActionContext& ctx, const UnlockDragonGenePayload& p) {
    const auto& state = *ctx.state;
    if (state.limits.IsClassic() && p.gene_id >= sim_rules::kDragonGeneCount) {
        return Reject(ActionRejectReason::InvalidGene, "gene id out of retail range");
    }
    if (p.combo_slot.has_value() && *p.combo_slot >= state.recorded_gene_combos.size()) {
        return Reject(ActionRejectReason::InvalidSlot, "gene combo slot out of range");
    }
    if (state.HasUnlockedGene(p.gene_id) && !p.combo_slot.has_value()) {
        return Reject(ActionRejectReason::AlreadyUnlocked, "dragon gene already unlocked");
    }
    return ActionValidation{.allowed = true};
}

[[nodiscard]] ActionValidation QueryPayload(const PartyActionContext& ctx, const CampRestPayload& p) {
    if (!p.is_inn && p.enforce_camp_once_flag && ctx.state->TestEventFlag(kCampRestEventFlag)) {
        return Reject(ActionRejectReason::CampRestBlocked, "already rested during this camp visit");
    }
    return ActionValidation{.allowed = true};
}

[[nodiscard]] ActionDelta ExecutePayload(PartyActionContext& ctx, const JoinPartyPayload& p) {
    auto& state = *ctx.state;
    ActionDelta delta{.affected_character_id = p.character_id};
    auto* rec = state.FindCharacterById(p.character_id);
    if (rec == nullptr) {
        delta.reject_reason = ActionRejectReason::InvalidCharacter;
        return delta;
    }
    // Matches Party_MemberJoin: marks PARTY_FLAG_JOINED even if active party is full (requesting swap screen).
    rec->party_flags |= kPartyFlagJoined;
    if (std::ranges::contains(state.field_order, p.character_id)) {
        delta.reject_reason = ActionRejectReason::MemberAlreadyActive;
        return delta;
    }
    if (state.limits.max_active_party > 0u && state.field_order.size() >= state.limits.max_active_party) {
        delta.executed = false;
        delta.reject_reason = ActionRejectReason::PartyFull;
        delta.requests_party_swap = true;
        return delta;
    }
    state.field_order.push_back(p.character_id);
    state.battle_order.push_back(p.character_id);
    delta.executed = true;
    delta.party_order_changed = true;
    return delta;
}

[[nodiscard]] ActionDelta ExecutePayload(PartyActionContext& ctx, const AddPartyMemberPayload& p) {
    auto& state = *ctx.state;
    ActionDelta delta{.affected_character_id = p.character_id};
    auto* rec = state.FindCharacterById(p.character_id);
    if (rec == nullptr) {
        delta.reject_reason = ActionRejectReason::InvalidCharacter;
        return delta;
    }
    rec->party_flags |= kPartyFlagJoined;
    if (p.lock_member) rec->party_flags |= kPartyFlagLocked;

    if (state.limits.max_active_party == 0u || state.field_order.size() < state.limits.max_active_party) {
        state.field_order.push_back(p.character_id);
        state.battle_order.push_back(p.character_id);
        delta.executed = true;
        delta.party_order_changed = true;
        return delta;
    }

    for (usize i = 0u; i < state.field_order.size(); ++i) {
        const u32 existing = state.field_order[i];
        const auto* existing_rec = state.FindCharacterById(existing);
        if (existing_rec != nullptr && (existing_rec->party_flags & kPartyFlagLocked) != 0u) continue;
        const auto bit = std::ranges::find(state.battle_order, existing);
        if (bit == state.battle_order.end()) continue;
        state.field_order[i] = p.character_id;
        *bit = p.character_id;
        delta.executed = true;
        delta.party_order_changed = true;
        return delta;
    }
    delta.reject_reason = ActionRejectReason::PartyFull;
    return delta;
}

[[nodiscard]] ActionDelta ExecutePayload(PartyActionContext& ctx, const RemovePartyMemberPayload& p) {
    auto& state = *ctx.state;
    ActionDelta delta{.affected_character_id = p.character_id};
    const usize prev_size = state.field_order.size();
    const auto fit = std::ranges::find(state.field_order, p.character_id);
    const auto bit = std::ranges::find(state.battle_order, p.character_id);
    if (fit == state.field_order.end() || bit == state.battle_order.end()) {
        delta.reject_reason = ActionRejectReason::MemberNotActive;
        return delta;
    }
    state.field_order.erase(fit);
    state.battle_order.erase(bit);

    // Retail Party_MemberRemove formation downgrade rules.
    if (prev_size == kFullParty && state.formation >= kFirstTrioFormation) state.formation = 0u;
    if (prev_size == 2u) state.formation = 0u;

    delta.executed = true;
    delta.party_order_changed = true;
    return delta;
}

[[nodiscard]] ActionDelta ExecutePayload(PartyActionContext& ctx, const SwapPartyOrderPayload& p) {
    auto& order = p.swap_battle_order ? ctx.state->battle_order : ctx.state->field_order;
    std::swap(order[p.first_slot], order[p.second_slot]);
    return ActionDelta{.executed = true, .party_order_changed = true};
}

[[nodiscard]] ActionDelta ExecutePayload(PartyActionContext& ctx, const SwapWithStandbyPayload& p) {
    auto& state = *ctx.state;
    const u32 old_id = state.field_order[p.active_slot];
    state.field_order[p.active_slot] = p.standby_character_id;
    if (const auto bit = std::ranges::find(state.battle_order, old_id); bit != state.battle_order.end()) {
        *bit = p.standby_character_id;
    }
    return ActionDelta{
        .executed = true,
        .affected_character_id = p.standby_character_id,
        .party_order_changed = true,
    };
}

[[nodiscard]] ActionDelta ExecutePayload(PartyActionContext& ctx, const SetFormationPayload& p) {
    ctx.state->formation = p.formation;
    return ActionDelta{.executed = true, .party_order_changed = true};
}

[[nodiscard]] ActionDelta ExecutePayload(PartyActionContext& ctx, const AddItemPayload& p) {
    ActionDelta delta{.affected_item_id = p.item_id};
    bool clamped = false;
    i64 added = 0;
    const bool ok = TryAddInventoryStack(*ctx.state, p.category, p.item_id, p.count, clamped, added);
    delta.executed = ok;
    delta.item_count_delta = added;
    delta.clamped = clamped;
    if (!ok) delta.reject_reason = clamped ? ActionRejectReason::StackLimitReached : ActionRejectReason::InventoryFull;
    return delta;
}

[[nodiscard]] ActionDelta ExecutePayload(PartyActionContext& ctx, const RemoveItemPayload& p) {
    ActionDelta delta{.affected_item_id = p.item_id};
    if (!TryRemoveInventoryStack(*ctx.state, p.category, p.item_id, p.count)) {
        delta.reject_reason = ActionRejectReason::InsufficientStock;
        return delta;
    }
    delta.executed = true;
    delta.item_count_delta = (p.category == ItemCategory::Vital) ? -1 : -p.count;
    return delta;
}

[[nodiscard]] ActionDelta ExecutePayload(PartyActionContext& ctx, const UseItemPayload& p) {
    auto& member = *ctx.state->FindCharacterBySlot(p.character_slot);
    const auto effect = Recovery(member, p.item_id);
    const auto result = ExecutePayload(ctx, RemoveItemPayload{.item_id = p.item_id});
    if (result.executed) {
        member.hp += effect.hp;
        member.ap += effect.ap;
        member.status &= static_cast<u16>(~effect.cured);
    }
    return result;
}

[[nodiscard]] ActionDelta ExecutePayload(PartyActionContext& ctx, const EquipItemPayload& p) {
    auto& state = *ctx.state;
    auto* rec = state.FindCharacterBySlot(p.character_slot);
    const u32 old_item = rec->equip.GetSlot(p.equip_slot);
    (void)TryRemoveInventoryStack(state, p.category, p.item_id, 1);
    if (old_item != 0u) {
        bool clamped = false;
        i64 added = 0;
        (void)TryAddInventoryStack(state, p.category, old_item, 1, clamped, added);
    }
    rec->equip.SetSlot(p.equip_slot, p.item_id);
    RebuildCharacterStats(*rec, ctx.catalog, state.limits, state.char_stat_bonuses);
    return ActionDelta{
        .executed = true,
        .item_count_delta = old_item != 0u ? 0 : -1,
        .affected_character_id = rec->character_id,
        .affected_item_id = p.item_id,
    };
}

[[nodiscard]] ActionDelta ExecutePayload(PartyActionContext& ctx, const UnequipItemPayload& p) {
    auto& state = *ctx.state;
    auto* rec = state.FindCharacterBySlot(p.character_slot);
    const u32 old_item = rec->equip.GetSlot(p.equip_slot);
    bool clamped = false;
    i64 added = 0;
    (void)TryAddInventoryStack(state, CategoryForEquipSlot(p.equip_slot), old_item, 1, clamped, added);
    rec->equip.SetSlot(p.equip_slot, 0u);
    RebuildCharacterStats(*rec, ctx.catalog, state.limits, state.char_stat_bonuses);
    return ActionDelta{
        .executed = true,
        .item_count_delta = added,
        .affected_character_id = rec->character_id,
        .affected_item_id = old_item,
        .clamped = clamped,
    };
}

[[nodiscard]] ActionDelta ExecutePayload(PartyActionContext& ctx, const AddZennyPayload& p) {
    auto& state = *ctx.state;
    const i64 before = state.zenny;
    const auto res = sim_rules::ApplyZennyAdd(state.zenny, p.amount, state.limits.rules);
    state.zenny = res.zenny;
    if (!p.skip_earned) {
        state.total_zenny_earned = SatAdd(state.total_zenny_earned, p.amount);
    }
    return ActionDelta{
        .executed = res.succeeded,
        .reject_reason = res.succeeded ? ActionRejectReason::None : ActionRejectReason::ZennyClamped,
        .zenny_delta = state.zenny - before,
        .clamped = res.clamped,
    };
}

[[nodiscard]] ActionDelta ExecutePayload(PartyActionContext& ctx, const SpendZennyPayload& p) {
    auto& state = *ctx.state;
    const auto res = sim_rules::TrySpendZenny(state.zenny, p.amount);
    if (!res.succeeded) return ActionDelta{.reject_reason = ActionRejectReason::InsufficientFunds};
    state.zenny = res.zenny;
    return ActionDelta{.executed = true, .zenny_delta = -p.amount};
}

[[nodiscard]] ActionDelta ExecutePayload(PartyActionContext& ctx, const ShopBuyPayload& p) {
    auto& state = *ctx.state;
    const i64 base_price =
        p.override_base_price >= 0 ? p.override_base_price : LookupItemBasePrice(p.category, p.item_id, ctx.catalog);
    const u32 discount_pct = state.ComputeActiveShopDiscountPercent(p.shop_id);
    const i64 unit_price = EvalBuyUnitPrice(ctx, base_price, discount_pct, p.category, p.item_id);
    const i64 total_cost = SatMul(unit_price, p.count);

    state.zenny -= total_cost;
    bool clamped = false;
    i64 added = 0;
    (void)TryAddInventoryStack(state, p.category, p.item_id, p.count, clamped, added);

    if (p.auto_equip) {
        if (auto* rec = state.FindCharacterBySlot(p.equip_character_slot)) {
            const u32 old_item = rec->equip.GetSlot(p.equip_slot);
            (void)TryRemoveInventoryStack(state, p.category, p.item_id, 1);
            if (old_item != 0u) {
                bool eq_clamped = false;
                i64 eq_added = 0;
                (void)TryAddInventoryStack(state, p.category, old_item, 1, eq_clamped, eq_added);
            }
            rec->equip.SetSlot(p.equip_slot, p.item_id);
            RebuildCharacterStats(*rec, ctx.catalog, state.limits, state.char_stat_bonuses);
        }
    }

    return ActionDelta{
        .executed = true,
        .zenny_delta = -total_cost,
        .item_count_delta = added,
        .affected_item_id = p.item_id,
        .clamped = clamped,
    };
}

[[nodiscard]] ActionDelta ExecutePayload(PartyActionContext& ctx, const ShopSellPayload& p) {
    auto& state = *ctx.state;
    const i64 base_price =
        p.override_base_price >= 0 ? p.override_base_price : LookupItemBasePrice(p.category, p.item_id, ctx.catalog);
    const i64 unit_price = EvalSellUnitPrice(ctx, base_price, p.category, p.item_id, p.is_antique_shop);
    const i64 proceeds = SatMul(unit_price, p.count);
    (void)TryRemoveInventoryStack(state, p.category, p.item_id, p.count);
    const i64 before = state.zenny;
    const auto zres = sim_rules::ApplyZennyAdd(state.zenny, proceeds, state.limits.rules);
    state.zenny = zres.zenny;
    return ActionDelta{
        .executed = true,
        .zenny_delta = state.zenny - before,
        .item_count_delta = -p.count,
        .affected_item_id = p.item_id,
        .clamped = zres.clamped,
    };
}

[[nodiscard]] ActionDelta ExecutePayload(PartyActionContext& ctx, const EnrollMasterPayload& p) {
    auto& state = *ctx.state;
    auto* rec = state.FindCharacterBySlot(p.character_slot);
    SetMasterBit(state.masters_met, p.master_id);
    SetMasterBit(state.masters_apprenticed, p.master_id);
    rec->master_id = p.master_id;
    rec->master_enroll_level = rec->level;
    if (const auto* m = FindMasterProto(ctx.catalog, p.master_id)) {
        rec->master_mods = sim_rules::MasterGrowthModifiers{
            .hp = m->hp_mod,
            .ap = m->ap_mod,
            .power = m->power_mod,
            .defense = m->defense_mod,
            .agility = m->agility_mod,
            .intelligence = m->intelligence_mod,
        };
    } else {
        rec->master_mods = {};
    }
    RebuildCharacterStats(*rec, ctx.catalog, state.limits, state.char_stat_bonuses);
    return ActionDelta{
        .executed = true,
        .affected_character_id = rec->character_id,
        .affected_master_id = p.master_id,
    };
}

[[nodiscard]] ActionDelta ExecutePayload(PartyActionContext& ctx, const QuitMasterPayload& p) {
    auto& state = *ctx.state;
    auto* rec = state.FindCharacterBySlot(p.character_slot);
    const u32 prev_master = rec->master_id;
    rec->master_id = kNoMaster;
    rec->master_mods = {};
    RebuildCharacterStats(*rec, ctx.catalog, state.limits, state.char_stat_bonuses);
    return ActionDelta{
        .executed = true,
        .affected_character_id = rec->character_id,
        .affected_master_id = prev_master,
    };
}

[[nodiscard]] ActionDelta ExecutePayload(PartyActionContext& ctx, const ClaimMasterLessonsPayload& p) {
    auto& state = *ctx.state;
    auto* rec = state.FindCharacterBySlot(p.character_slot);
    ActionDelta delta{
        .executed = true,
        .affected_character_id = rec->character_id,
        .affected_master_id = p.master_id,
    };
    const i64 diff = rec->level - rec->master_enroll_level;
    if (diff < 0) return delta;

    // Special 3-level master unlocks matching Master_LessonGrant in sisyou/00/master.c.
    if (p.master_id == kMasterBais && diff >= kMasterLessonLevels && (state.party_menu_flags & kBaisFormation) == 0u) {
        state.party_menu_flags |= kBaisFormation;
        return delta;
    }
    if (p.master_id == kMasterLang && diff >= kMasterLessonLevels && !state.TestEventFlag(kLangLyreEventFlag)) {
        bool clamped = false;
        i64 added = 0;
        if (TryAddInventoryStack(state, ItemCategory::Accessory, kAccessoryCupidsLyreId, 1, clamped, added)) {
            state.SetEventFlag(kLangLyreEventFlag);
            delta.item_count_delta = added;
            delta.affected_item_id = kAccessoryCupidsLyreId;
        }
        return delta;
    }
    if (p.master_id == kMasterLee && diff >= kMasterLessonLevels && (state.party_menu_flags & kLeeFormation) == 0u) {
        state.party_menu_flags |= kLeeFormation;
        return delta;
    }
    if (p.master_id == kMasterWynn && diff >= kMasterLessonLevels && (state.party_menu_flags & kWynnFormation) == 0u) {
        state.party_menu_flags |= kWynnFormation;
        return delta;
    }

    const auto* master = FindMasterProto(ctx.catalog, p.master_id);
    if (master == nullptr) return delta;

    for (const auto& milestone : master->milestones) {
        if (std::cmp_less(diff, milestone.levels_required)) continue;
        if (state.HasLearnedAbility(milestone.ability_index)) continue;
        if (!AddAbilityToCharacter(*rec, milestone.ability_index, ctx.catalog, state.limits)) continue;
        state.MarkLearnedAbility(milestone.ability_index);
        delta.learned_abilities.push_back(milestone.ability_index);
        if (!p.teach_all_available) break;
    }
    return delta;
}

[[nodiscard]] ActionDelta ExecutePayload(PartyActionContext& ctx, const GrantExpPayload& p) {
    auto& state = *ctx.state;
    auto* rec = state.FindCharacterBySlot(p.character_slot);
    const i64 before_exp = rec->exp;
    rec->exp = sim_rules::ApplyExpGain(rec->exp, p.exp_gain, state.limits.rules);
    ActionDelta delta{
        .executed = true,
        .exp_delta = rec->exp - before_exp,
        .affected_character_id = rec->character_id,
    };

    const auto growth = BuildGrowthTable(FindCharProto(ctx.catalog, p.character_slot), p.override_growth);
    if (!growth.empty()) {
        sim_rules::CharacterProgressionState prog{
            .level = rec->level,
            .exp = rec->exp,
            .base_max_hp = rec->base_stats.max_hp,
            .base_max_ap = rec->base_stats.max_ap,
            .base_power = rec->base_stats.power,
            .base_defense = rec->base_stats.defense,
            .base_agility = rec->base_stats.agility,
            .base_intelligence = rec->base_stats.intelligence,
            .master_mods = rec->master_mods,
        };
        const auto outcome = ctx.rules != nullptr ? ctx.rules->EvaluateLevelUps(prog, growth)
                                                  : sim_rules::ApplyCharacterLevelUps(prog, growth, state.limits.rules);
        if (outcome.levels_gained > 0) {
            rec->level = outcome.updated.level;
            rec->base_stats.max_hp = outcome.updated.base_max_hp;
            rec->base_stats.max_ap = outcome.updated.base_max_ap;
            rec->base_stats.power = outcome.updated.base_power;
            rec->base_stats.defense = outcome.updated.base_defense;
            rec->base_stats.agility = outcome.updated.base_agility;
            rec->base_stats.intelligence = outcome.updated.base_intelligence;
            for (const u32 ab : outcome.learned_abilities) {
                if (AddAbilityToCharacter(*rec, ab, ctx.catalog, state.limits)) {
                    delta.learned_abilities.push_back(ab);
                }
            }
            RebuildCharacterStats(*rec, ctx.catalog, state.limits, state.char_stat_bonuses);
            delta.levels_gained = outcome.levels_gained;
        }
    }
    return delta;
}

[[nodiscard]] ActionDelta ExecutePayload(PartyActionContext& ctx, const UnlockDragonGenePayload& p) {
    auto& state = *ctx.state;
    if (p.gene_id < std::numeric_limits<u64>::digits) {
        state.unlocked_genes_mask |= (u64{1u} << p.gene_id);
    } else if (!std::ranges::contains(state.extra_unlocked_genes, p.gene_id)) {
        state.extra_unlocked_genes.push_back(p.gene_id);
    }
    if (p.combo_slot.has_value() && *p.combo_slot < state.recorded_gene_combos.size()) {
        state.recorded_gene_combos[*p.combo_slot] = p.combo_value;
    }
    return ActionDelta{.executed = true, .affected_gene_id = p.gene_id};
}

[[nodiscard]] ActionDelta ExecutePayload(PartyActionContext& ctx, const CampRestPayload& p) {
    auto& state = *ctx.state;
    // Matches Shop_RestoreParty(reset_slots = p.is_inn ? 1 : 0).
    for (auto& rec : state.roster) {
        if (p.is_inn) {
            rec.fatigue = 0u;
            rec.status &= static_cast<u16>(~(sim_rules::kStatusConfused | sim_rules::kStatusPoisoned));
            rec.willpower = rec.derived_stats.willpower;
        }
        rec.inoculations = 0u;
        RebuildCharacterStats(rec, ctx.catalog, state.limits, state.char_stat_bonuses);
        rec.hp = rec.derived_stats.max_hp;
        rec.ap = rec.derived_stats.max_ap;
        rec.status &= static_cast<u16>(~sim_rules::kStatusLowHp);
    }
    if (TestMasterBit(state.masters_met, kMasterFahl) && !TestMasterBit(state.masters_apprenticed, kMasterFahl) &&
        state.master_battle_streak < kFahlStreakLimit) {
        state.master_battle_streak = 0u;
    }
    if (!p.is_inn && !p.desert_camp) {
        state.SetEventFlag(kCampRestEventFlag);
    }
    return ActionDelta{.executed = true};
}

} // namespace

ActionValidation GameAction::Query() const {
    if (m_ctx.state == nullptr) return Reject(ActionRejectReason::MissingContext, "null party state");
    return std::visit([&](const auto& payload) { return QueryPayload(m_ctx, payload); }, m_payload);
}

ActionDelta GameAction::Execute() {
    if (m_ctx.state == nullptr) return ActionDelta{.reject_reason = ActionRejectReason::MissingContext};

    // Retail parity note: JoinParty marks PARTY_FLAG_JOINED even when full; AddItem and AddZenny clamp on classic cap.
    const ActionValidation validation = Query();
    if (!validation.allowed) {
        if (const auto* join = std::get_if<JoinPartyPayload>(&m_payload);
            join != nullptr && validation.reason == ActionRejectReason::PartyFull) {
            return ExecutePayload(m_ctx, *join);
        }
        if (const auto* add_item = std::get_if<AddItemPayload>(&m_payload);
            add_item != nullptr && validation.reason == ActionRejectReason::StackLimitReached) {
            return ExecutePayload(m_ctx, *add_item);
        }
        if (const auto* add_z = std::get_if<AddZennyPayload>(&m_payload);
            add_z != nullptr && validation.reason == ActionRejectReason::ZennyClamped) {
            return ExecutePayload(m_ctx, *add_z);
        }
        return ActionDelta{.executed = false, .reject_reason = validation.reason};
    }

    return std::visit([&](const auto& payload) { return ExecutePayload(m_ctx, payload); }, m_payload);
}

} // namespace bof3::sim_party
