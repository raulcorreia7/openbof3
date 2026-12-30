#include "shop_controller.hpp"

#include <bof3/systems/core/catalog_view.hpp>
#include <bof3/systems/core/dispatch_table.hpp>
#include <bof3/systems/core/rule_pipelines.hpp>

#include <algorithm>
#include <ankerl/unordered_dense.h>
#include <array>
#include <charconv>
#include <cmath>
#include <format>
#include <limits>
#include <utility>

namespace bof3::menu {
namespace {

constexpr u32 kMaxBuyQuantity = 99u;
constexpr usize kRootMenuRows = 3u;
constexpr u32 kCategoryWeapon = 1u;
constexpr u32 kCategoryArmor = 2u;
constexpr u32 kCategoryAccessory = 3u;
constexpr u32 kCategoryConsumable = 0u;
constexpr u32 kFishingGearFirstId = 28u;
constexpr u32 kFishingGearLastId = 55u;
constexpr u32 kFirstFishId = 56u;
constexpr usize kFishKeyPrefixLen = 5u;
constexpr usize kShopModeCount = 10u;
constexpr u8 kMaxElementalResistRank = 7u;
constexpr StrView kInocModNamespace = "bof3";
constexpr StrView kInocModKey = "inoculations";

[[nodiscard]] u32 ParseU32(StrView text, u32 fallback) noexcept {
    u32 out = fallback;
    const auto res = std::from_chars(text.data(), text.data() + text.size(), out);
    return res.ec == std::errc{} ? out : fallback;
}

[[nodiscard]] bool IsFishingGearItem(const Item& item) noexcept {
    return item.category == kCategoryAccessory && item.id >= kFishingGearFirstId && item.id <= kFishingGearLastId;
}

[[nodiscard]] core::CatalogView ResolveShopCatalog(const GameContent& content,
                                                   const core::CatalogView* bound) noexcept {
    if (bound != nullptr) return *bound;
    return core::CatalogView{content};
}

[[nodiscard]] bool MatchesTab(const Item& item, ShopTab tab) noexcept {
    switch (tab) {
    case ShopTab::All:
    case ShopTab::Count:
        return true;
    case ShopTab::Weapons:
        return item.category == kCategoryWeapon;
    case ShopTab::Armor:
        return item.category == kCategoryArmor;
    case ShopTab::Accessories:
        return item.category == kCategoryAccessory;
    case ShopTab::Items:
        return item.category == kCategoryConsumable;
    }
    return true;
}

[[nodiscard]] i64 ComputeUnitPrice(const Item& item, ShopSide side, const ShopConfig& cfg,
                                   const party::Inventory* inventory = nullptr) noexcept {
    const ShopPrices pricing{};
    const i64 base = std::max<i64>(1, static_cast<i64>(item.price));
    i64 price = 1;
    if (side == ShopSide::Buy) {
        ShopDiscounts discounts = cfg.discounts;
        if (inventory != nullptr && discounts.accepts_flier &&
            party::HasVitalItem(*inventory, party::VitalItemId::Flier)) {
            discounts.flier = true;
        }
        const u32 pct = pricing.percent(discounts);
        price = std::max<i64>(1, pricing.buy(base, pct));
    } else {
        price = std::max<i64>(1, pricing.sell(base, item.category, item.id, cfg.antique_buyer));
    }
    if (const auto active = core::CurrentActiveRules(); active.rules != nullptr) {
        const ::core::StrID pipe =
            side == ShopSide::Buy ? ::core::StrID{"shop.buy_price"} : ::core::StrID{"shop.sell_price"};
        const std::array<std::pair<StrView, ::core::f64>, 3u> params{{
            {"item_id", static_cast<::core::f64>(item.id)},
            {"category", static_cast<::core::f64>(item.category)},
            {"base_price", static_cast<::core::f64>(base)},
        }};
        const auto ruled = core::EvaluateLuauRule(active.rules, pipe, static_cast<::core::f64>(price),
                                                  side == ShopSide::Buy ? "buy" : "sell", params);
        if (!ruled.cancelled) {
            price = std::max<i64>(1, static_cast<i64>(std::llround(ruled.value)));
        }
    }
    return price;
}

[[nodiscard]] i64 ResolveShopQuantityCap(const core::ActiveRuleContext& active, StrView tag) noexcept {
    i64 cap =
        active.vanilla_caps ? static_cast<i64>(kMaxBuyQuantity) : static_cast<i64>(std::numeric_limits<u32>::max());
    if (active.rules != nullptr) {
        const auto stack_res =
            core::EvaluateLuauRule(active.rules, ::core::StrID{"bof3.stack_limit"}, static_cast<::core::f64>(cap), tag);
        if (!stack_res.cancelled && stack_res.value >= 1.0) {
            cap = std::min<i64>(cap, static_cast<i64>(std::llround(stack_res.value)));
        }
    }
    return std::max<i64>(1, cap);
}

[[nodiscard]] i64 ResolveShopStackLimit(const core::ActiveRuleContext& active, i64 candidate_total,
                                        StrView tag) noexcept {
    i64 stack_cap = active.vanilla_caps ? static_cast<i64>(kMaxBuyQuantity) : party::kUnboundStackCap;
    if (active.rules != nullptr) {
        const auto res = core::EvaluateLuauRule(active.rules, ::core::StrID{"bof3.stack_limit"},
                                                static_cast<::core::f64>(candidate_total), tag);
        if (!res.cancelled && res.value >= 1.0 && res.value < static_cast<::core::f64>(candidate_total)) {
            const i64 ruled_cap = static_cast<i64>(std::llround(res.value));
            stack_cap = stack_cap > 0 ? std::min(stack_cap, ruled_cap) : ruled_cap;
        }
    }
    return stack_cap;
}

} // namespace

core::StrID ShopController::ItemStackId(u32 category, u32 item_id) {
    return party::MakeItemStackId(category, item_id);
}

usize ShopController::InoculationResistSlot(InoculationType type) noexcept {
    constexpr std::array<usize, static_cast<usize>(InoculationType::Count)> kSlots{{0u, 1u, 2u, 3u, 4u, 6u, 7u, 8u}};
    const auto idx = static_cast<usize>(type);
    return idx < kSlots.size() ? kSlots[idx] : 0u;
}

StrView ShopController::InoculationName(InoculationType type) noexcept {
    constexpr std::array<StrView, static_cast<usize>(InoculationType::Count)> kNames{
        {"Fire", "Frost", "Electric", "Earth", "Wind", "Psionic", "Status", "Death"}};
    const auto idx = static_cast<usize>(type);
    return idx < kNames.size() ? kNames[idx] : "Fire";
}

i64 ShopController::InoculationCost(const party::Character& ch) noexcept {
    const i64 lvl = std::max<i64>(1, ch.progression.level > 0 ? ch.progression.level : ch.stats.level);
    return lvl * kInoculationCostPerLevel;
}

u8 ShopController::GetCharacterInoculation(const party::Character& ch) noexcept {
    if (const auto* val = ch.mod_data.Find(kInocModNamespace, kInocModKey)) {
        if (const auto* mask = std::get_if<i64>(val)) {
            return static_cast<u8>(*mask & 0xFF);
        }
    }
    return 0u;
}

bool ShopController::ApplyInoculation(party::Character& ch, InoculationType type, party::Inventory& inventory) {
    const auto bit_idx = static_cast<u8>(type);
    if (bit_idx >= static_cast<u8>(InoculationType::Count)) return false;
    if (GetCharacterInoculation(ch) != 0u) return false;
    const i64 cost = InoculationCost(ch);
    if (inventory.currency < cost) return false;
    inventory.currency -= cost;
    const u8 mask = static_cast<u8>(1u << bit_idx);
    ch.mod_data.SetInt(kInocModNamespace, kInocModKey, static_cast<i64>(mask));
    const usize slot = InoculationResistSlot(type);
    const u32 boosted = std::min<u32>(kMaxElementalResistRank,
                                      static_cast<u32>(ch.affinity.resistance[slot]) + kInoculationResistBonus);
    ch.affinity.resistance[slot] = static_cast<u8>(boosted);
    return true;
}

bool ShopController::ClearInoculation(party::Character& ch) noexcept {
    const u8 mask = GetCharacterInoculation(ch);
    if (mask == 0u) return false;
    for (u8 i = 0u; i < static_cast<u8>(InoculationType::Count); ++i) {
        if ((mask & static_cast<u8>(1u << i)) == 0u) continue;
        const usize slot = InoculationResistSlot(static_cast<InoculationType>(i));
        const u8 cur = ch.affinity.resistance[slot];
        ch.affinity.resistance[slot] =
            cur > kInoculationResistBonus ? static_cast<u8>(cur - kInoculationResistBonus) : 0u;
    }
    (void)ch.mod_data.Erase(kInocModNamespace, kInocModKey);
    return true;
}

void ShopController::Open(u32 store_index, const GameContent& content, const ShopConfig& config, sim::EventBus* bus,
                          const core::CatalogView* catalog) {
    m_store_index = store_index;
    m_config = config;
    if (catalog != nullptr) m_catalog = catalog;
    m_tab = ShopTab::All;
    m_side = ShopSide::Buy;
    m_root_row = 0u;
    m_row = 0u;
    m_quantity = 1u;
    m_confirm_yes = true;
    m_equip_prompt_open = false;
    m_equip_member_idx = 0u;
    if (config.inoculation_clinic) {
        m_mode = ShopMode::InoculationMember;
        m_inoc_member_idx = 0u;
        m_inoc_type = InoculationType::Fire;
        m_status = "Choose a member for Inoculation.";
    } else if (config.manillo_barter) {
        m_mode = ShopMode::ManilloBarter;
        RebuildManilloOffers(content);
        m_status = "Manillo: Trade fish for rare goods!";
    } else {
        m_mode = ShopMode::Root;
        m_status = "Welcome! How can I help you?";
        RebuildBuyListings(content);
    }
    if (bus != nullptr) {
        bus->Trigger<ShopOpened>(ShopOpened{store_index});
    }
}

void ShopController::OpenManilloBarter(u32 spot_index, const GameContent& content, const core::CatalogView* catalog,
                                       sim::EventBus* bus) {
    ShopConfig cfg{};
    cfg.manillo_barter = true;
    cfg.manillo_spot_index = spot_index;
    cfg.offers_equip_on_buy = true;
    Open(spot_index, content, cfg, bus, catalog);
}

void ShopController::OpenInoculation(sim::EventBus* bus) {
    m_config = ShopConfig{.inoculation_clinic = true};
    m_mode = ShopMode::InoculationMember;
    m_inoc_member_idx = 0u;
    m_inoc_type = InoculationType::Fire;
    m_confirm_yes = true;
    m_equip_prompt_open = false;
    m_status = "Choose a member for Inoculation.";
    if (bus != nullptr) {
        bus->Trigger<ShopOpened>(ShopOpened{0u});
    }
}

void ShopController::SetManilloOffers(Span<const ShopManilloOffer> offers) {
    m_manillo_offers.assign(offers.begin(), offers.end());
    m_row = 0u;
}

void ShopController::Close() noexcept {
    m_mode = ShopMode::Closed;
    m_equip_prompt_open = false;
    m_equip_prompt_yes = true;
    m_listings.clear();
    m_manillo_offers.clear();
}

u32 ShopController::MaxQuantityForSelection(const party::Inventory& inventory) const noexcept {
    if (m_row >= m_listings.size()) return 1u;
    const ShopListing& entry = m_listings[m_row];
    const auto active = core::CurrentActiveRules();
    const i64 qty_cap = ResolveShopQuantityCap(active, m_side == ShopSide::Buy ? "buy" : "sell");
    if (m_side == ShopSide::Buy) {
        if (entry.unit_price <= 0) return static_cast<u32>(qty_cap);
        if (inventory.currency < entry.unit_price) return 1u;
        const i64 affordable = inventory.currency / entry.unit_price;
        return static_cast<u32>(std::clamp<i64>(affordable, 1, qty_cap));
    }
    const i64 owned = party::StackCount(inventory, ItemStackId(entry.category, entry.item_id));
    return static_cast<u32>(std::clamp<i64>(owned, 1, qty_cap));
}

void ShopController::SetTab(ShopTab tab, const GameContent& content) {
    if (static_cast<u8>(tab) >= static_cast<u8>(ShopTab::Count)) return;
    m_tab = tab;
    m_row = 0u;
    if (m_side == ShopSide::Buy) {
        RebuildBuyListings(content);
    }
}

void ShopController::RebuildBuyListings(const GameContent& content) {
    m_listings.clear();
    const core::CatalogView view = ResolveShopCatalog(content, m_catalog);
    const auto store = view.ResolveShop(m_store_index);
    if (!store.has_value()) return;
    const ShopPrices pricing{};
    for (const auto& [category, item_id] : store->slots) {
        const auto item = view.ResolveItem(item_id);
        if (!item.has_value() || !MatchesTab(*item, m_tab)) continue;
        const u32 resolved_category = category != 0u ? category : item->category;
        m_listings.push_back(ShopListing{
            .item_id = item->id,
            .category = resolved_category,
            .slot = item->slot,
            .unit_price = ComputeUnitPrice(*item, ShopSide::Buy, m_config),
            .offer_equip = pricing.offer_equip(m_config.offers_equip_on_buy, resolved_category != kCategoryConsumable,
                                               IsFishingGearItem(*item)),
        });
    }
}

void ShopController::RebuildSellListings(const GameContent& content, const party::Inventory& inventory) {
    m_listings.clear();
    const core::CatalogView view = ResolveShopCatalog(content, m_catalog);
    ankerl::unordered_dense::set<u32> seen{};
    auto try_add = [&](const Item& resolved) {
        if (!seen.insert(resolved.id).second || !MatchesTab(resolved, m_tab)) return;
        const core::StrID stack_id = ItemStackId(resolved.category, resolved.id);
        if (party::StackCount(inventory, stack_id) <= 0) return;
        m_listings.push_back(ShopListing{
            .item_id = resolved.id,
            .category = resolved.category,
            .slot = resolved.slot,
            .unit_price = ComputeUnitPrice(resolved, ShopSide::Sell, m_config),
            .offer_equip = false,
        });
    };
    for (const Item& base : content.items) {
        if (const auto resolved = view.ResolveItem(base.id)) try_add(*resolved);
    }
    if (const sim::PrototypeDb* db = view.Prototypes()) {
        for (const StrView cat : {"item", "equipment"}) {
            for (const Str& id : db->Ids(cat)) {
                const u32 num_id = view.StableIds() != nullptr
                                       ? view.StableIds()->FindNumericId(cat, id).value_or(
                                             core::StableIdRegistry::DeterministicCustomId(cat, id))
                                       : core::StableIdRegistry::DeterministicCustomId(cat, id);
                if (const auto resolved = view.ResolveItem(num_id)) try_add(*resolved);
            }
        }
    }
}

void ShopController::RebuildManilloOffers(const GameContent& content) {
    m_manillo_offers.clear();
    const core::CatalogView view = ResolveShopCatalog(content, m_catalog);
    const sim::PrototypeDb* db = view.Prototypes();
    if (db == nullptr) return;

    std::vector<u32> allowed_trade_ids{};
    const auto spot_key = std::to_string(m_config.manillo_spot_index);
    if (const auto* spot_rec = db->find("fishing_spot", spot_key)) {
        constexpr usize kSpotTradeSlots = 10u;
        for (usize i = 0u; i < kSpotTradeSlots; ++i) {
            const Str k = "trade_" + std::to_string(i);
            if (spot_rec->numbers.contains(k)) {
                allowed_trade_ids.push_back(core::CatalogView::ReadU32(*spot_rec, k, 0u));
            }
        }
    }

    const ShopPrices pricing{};
    for (const auto& id : db->Ids("manillo")) {
        const auto* rec = db->find("manillo", id);
        if (rec == nullptr) continue;
        const u32 tid = ParseU32(rec->id, 0u);
        if (!allowed_trade_ids.empty() && std::ranges::find(allowed_trade_ids, tid) == allowed_trade_ids.end()) {
            continue;
        }
        ShopManilloOffer offer{};
        offer.trade_id = tid;
        offer.item_id = core::CatalogView::ReadU32(*rec, "item", 0u);
        offer.category = core::CatalogView::ReadU32(*rec, "category", 0u);
        if (const auto item = view.ResolveItem(offer.item_id)) {
            offer.slot = item->slot;
            offer.offer_equip = pricing.offer_equip(m_config.offers_equip_on_buy, offer.category != kCategoryConsumable,
                                                    IsFishingGearItem(*item));
        }
        for (const auto& [k, v] : rec->numbers) {
            if (!k.starts_with("fish_") || v <= 0.0) continue;
            const u32 fish_id = ParseU32(StrView{k}.substr(kFishKeyPrefixLen), 0u);
            if (fish_id >= kFirstFishId) {
                offer.fish_cost.push_back({fish_id, static_cast<u32>(std::llround(v))});
            }
        }
        std::ranges::sort(offer.fish_cost, {}, &ShopBarterIngredient::fish_id);
        m_manillo_offers.push_back(std::move(offer));
    }
    std::ranges::sort(m_manillo_offers, {}, &ShopManilloOffer::trade_id);
}

bool ShopController::CanAffordManilloOffer(usize index, const party::Inventory& inventory) const noexcept {
    if (index >= m_manillo_offers.size()) return false;
    const auto& offer = m_manillo_offers[index];
    if (offer.fish_cost.empty()) return false;
    for (const auto& ing : offer.fish_cost) {
        if (party::StackCount(inventory, ItemStackId(kCategoryConsumable, ing.fish_id)) <
            static_cast<i64>(ing.quantity)) {
            return false;
        }
    }
    return true;
}

bool ShopController::BarterManilloOffer(usize index, const GameContent& content, party::Inventory& inventory,
                                        party::PartyRoster* roster) {
    if (!CanAffordManilloOffer(index, inventory)) {
        m_status = "Not enough fish for Manillo trade.";
        return false;
    }
    const ShopManilloOffer& offer = m_manillo_offers[index];
    for (const auto& ing : offer.fish_cost) {
        (void)party::RemoveStack(inventory, ItemStackId(kCategoryConsumable, ing.fish_id),
                                 static_cast<i64>(ing.quantity));
    }
    const auto active = core::CurrentActiveRules();
    const core::StrID stack_id = ItemStackId(offer.category, offer.item_id);
    const i64 stack_cap = ResolveShopStackLimit(active, party::StackCount(inventory, stack_id) + 1, "buy");
    (void)party::AddStack(inventory, stack_id, 1, stack_cap);
    const core::CatalogView view = ResolveShopCatalog(content, m_catalog);
    const auto item = view.ResolveItem(offer.item_id);
    if (offer.offer_equip && roster != nullptr) {
        m_equip_prompt_open = true;
        m_equip_prompt_yes = true;
        m_equip_member_idx = 0u;
        m_last_bought_item_id = offer.item_id;
        m_last_bought_category = offer.category;
        m_last_bought_slot = offer.slot;
        m_status = "Traded! Equip now?";
    } else {
        m_status = item.has_value() ? std::format("Traded for {}!", item->name) : Str{"Manillo trade complete!"};
    }
    return true;
}

bool ShopController::BuyItem(u32 item_id, u32 quantity, const GameContent& content, party::Inventory& inventory) {
    if (quantity == 0u) return false;
    const core::CatalogView view = ResolveShopCatalog(content, m_catalog);
    const auto item = view.ResolveItem(item_id);
    if (!item.has_value()) return false;
    const i64 total_cost = ComputeUnitPrice(*item, ShopSide::Buy, m_config, &inventory) * static_cast<i64>(quantity);
    if (inventory.currency < total_cost) {
        m_status = "Not enough Zenny.";
        return false;
    }
    inventory.currency -= total_cost;
    const core::StrID stack_id = ItemStackId(item->category, item->id);
    const auto active = core::CurrentActiveRules();
    const i64 candidate_total = party::StackCount(inventory, stack_id) + static_cast<i64>(quantity);
    const i64 stack_cap = ResolveShopStackLimit(active, candidate_total, "buy");
    (void)party::AddStack(inventory, stack_id, static_cast<i64>(quantity), stack_cap);
    m_status = std::format("Bought {} x{} for {} Z.", item->name, quantity, total_cost);
    return true;
}

bool ShopController::SellItem(u32 item_id, u32 quantity, const GameContent& content, party::Inventory& inventory) {
    if (quantity == 0u) return false;
    const core::CatalogView view = ResolveShopCatalog(content, m_catalog);
    const auto item = view.ResolveItem(item_id);
    if (!item.has_value()) return false;
    const core::StrID stack_id = ItemStackId(item->category, item->id);
    if (!party::RemoveStack(inventory, stack_id, static_cast<i64>(quantity))) {
        m_status = "Not enough items to sell.";
        return false;
    }
    const i64 payout = ComputeUnitPrice(*item, ShopSide::Sell, m_config) * static_cast<i64>(quantity);
    i64 next_currency = inventory.currency + payout;
    if (const auto active = core::CurrentActiveRules(); active.rules != nullptr) {
        const auto cap_res = core::EvaluateLuauRule(active.rules, ::core::StrID{"bof3.zenny_limit"},
                                                    static_cast<::core::f64>(next_currency), "sell");
        if (!cap_res.cancelled) {
            next_currency = std::max<i64>(0, static_cast<i64>(std::llround(cap_res.value)));
        }
    }
    inventory.currency = next_currency;
    m_status = std::format("Sold {} x{} for {} Z.", item->name, quantity, payout);
    return true;
}

void ShopController::TickRoot(u32 repeated, u32 pressed, const GameContent& content,
                              const party::Inventory& inventory) {
    if ((repeated & sdk::kInputUp) != 0u) m_root_row = (m_root_row + kRootMenuRows - 1u) % kRootMenuRows;
    if ((repeated & sdk::kInputDown) != 0u) m_root_row = (m_root_row + 1u) % kRootMenuRows;
    if ((pressed & sdk::kInputCancel) != 0u) {
        Close();
        return;
    }
    if ((pressed & sdk::kInputConfirm) != 0u) {
        if (m_root_row == 0u) {
            m_side = ShopSide::Buy;
            m_mode = ShopMode::Buy;
            m_row = 0u;
            RebuildBuyListings(content);
        } else if (m_root_row == 1u) {
            m_side = ShopSide::Sell;
            m_mode = ShopMode::Sell;
            m_row = 0u;
            RebuildSellListings(content, inventory);
        } else {
            Close();
        }
    }
}

void ShopController::TickList(u32 repeated, u32 pressed, const GameContent& content,
                              const party::Inventory& inventory) {
    if ((pressed & sdk::kInputCancel) != 0u) {
        m_mode = ShopMode::Root;
        return;
    }
    if ((pressed & sdk::kInputLeft) != 0u) {
        const auto n = static_cast<usize>(ShopTab::Count);
        m_tab = static_cast<ShopTab>((static_cast<usize>(m_tab) + n - 1u) % n);
        m_row = 0u;
        if (m_side == ShopSide::Buy) {
            RebuildBuyListings(content);
        } else {
            RebuildSellListings(content, inventory);
        }
        return;
    }
    if ((pressed & sdk::kInputRight) != 0u) {
        const auto n = static_cast<usize>(ShopTab::Count);
        m_tab = static_cast<ShopTab>((static_cast<usize>(m_tab) + 1u) % n);
        m_row = 0u;
        if (m_side == ShopSide::Buy) {
            RebuildBuyListings(content);
        } else {
            RebuildSellListings(content, inventory);
        }
        return;
    }
    if (m_listings.empty()) return;
    const usize count = m_listings.size();
    if ((repeated & sdk::kInputUp) != 0u) m_row = (m_row + count - 1u) % count;
    if ((repeated & sdk::kInputDown) != 0u) m_row = (m_row + 1u) % count;
    if ((pressed & sdk::kInputConfirm) != 0u) {
        m_quantity = 1u;
        m_mode = ShopMode::Quantity;
    }
}

void ShopController::TickQuantity(u32 repeated, u32 pressed, const party::Inventory& inventory) {
    if ((pressed & sdk::kInputCancel) != 0u) {
        m_mode = m_side == ShopSide::Buy ? ShopMode::Buy : ShopMode::Sell;
        return;
    }
    constexpr u32 kBulkQtyStep = 10u;
    const u32 max_qty = MaxQuantityForSelection(inventory);
    const u32 step_mask = repeated | pressed;
    if ((step_mask & sdk::kInputNext) != 0u) {
        m_quantity = std::min(max_qty, m_quantity + kBulkQtyStep);
    } else if ((step_mask & sdk::kInputPrevious) != 0u) {
        m_quantity = m_quantity > kBulkQtyStep ? (m_quantity - kBulkQtyStep) : 1u;
    } else if ((repeated & (sdk::kInputUp | sdk::kInputRight)) != 0u && m_quantity < max_qty) {
        ++m_quantity;
    } else if ((repeated & (sdk::kInputDown | sdk::kInputLeft)) != 0u && m_quantity > 1u) {
        --m_quantity;
    }
    m_quantity = std::clamp(m_quantity, 1u, max_qty);
    if ((pressed & sdk::kInputConfirm) != 0u) {
        m_confirm_yes = true;
        m_mode = ShopMode::Confirm;
    }
}

void ShopController::TickEquipPrompt(u32 repeated, u32 pressed, const GameContent& content, party::Inventory& inventory,
                                     party::PartyRoster* roster) {
    if (((repeated | pressed) & (sdk::kInputUp | sdk::kInputDown)) != 0u) {
        m_equip_prompt_yes = !m_equip_prompt_yes;
        return;
    }
    if (roster != nullptr && roster->active_members.size() >= 2u &&
        ((repeated | pressed) & (sdk::kInputLeft | sdk::kInputRight)) != 0u) {
        const usize n = roster->active_members.size();
        const bool left = ((repeated | pressed) & sdk::kInputLeft) != 0u;
        m_equip_member_idx = (m_equip_member_idx + (left ? (n - 1u) : 1u)) % n;
        return;
    }
    if ((pressed & sdk::kInputCancel) != 0u) {
        m_equip_prompt_open = false;
        return;
    }
    if ((pressed & sdk::kInputConfirm) == 0u) return;
    if (m_equip_prompt_yes && roster != nullptr && !roster->active_members.empty()) {
        const core::CatalogView view = ResolveShopCatalog(content, m_catalog);
        if (const auto item = view.ResolveItem(m_last_bought_item_id); item.has_value()) {
            constexpr u32 kMaxEquipSlotIdx = 5u;
            const auto base_slot = static_cast<EquipSlot>(std::min<u32>(m_last_bought_slot, kMaxEquipSlotIdx));
            const core::StrID stack_id = ItemStackId(m_last_bought_category, m_last_bought_item_id);
            const usize n = roster->active_members.size();
            const usize start = m_equip_member_idx % n;
            for (usize offset = 0u; offset < n; ++offset) {
                const CharacterId member = roster->active_members[(start + offset) % n];
                const auto* ch = roster->Find(member);
                if (ch == nullptr) continue;
                constexpr u32 kMaxCharBitShift = 32u;
                const u32 char_bit =
                    ch->identity.character_id < kMaxCharBitShift ? (1u << ch->identity.character_id) : 0u;
                if (!CampMenu::IsItemEligible(*item, char_bit)) continue;
                // Retail Shop_Equip: prefer empty Acc2 if Acc1 is occupied when buying accessories.
                EquipSlot slot = base_slot;
                if (m_last_bought_category == kCategoryAccessory &&
                    ch->unique_gear.Find(CampMenu::EquipSlotId(EquipSlot::Acc1)).Valid() &&
                    !ch->unique_gear.Find(CampMenu::EquipSlotId(EquipSlot::Acc2)).Valid()) {
                    slot = EquipSlot::Acc2;
                }
                if (party::RemoveStack(inventory, stack_id, 1) &&
                    CampMenu::EquipItem(*roster, member, inventory, *item, slot, char_bit, &content)) {
                    m_status = std::format("Equipped {}.", item->name);
                    break;
                }
            }
        }
    }
    m_equip_prompt_open = false;
}

void ShopController::TickManilloBarter(u32 repeated, u32 pressed, const GameContent& content,
                                       party::Inventory& inventory, party::PartyRoster* roster) {
    if ((pressed & sdk::kInputCancel) != 0u) {
        Close();
        return;
    }
    if (m_manillo_offers.empty()) return;
    const usize count = m_manillo_offers.size();
    if (m_row >= count) m_row = count - 1u;
    if ((repeated & sdk::kInputUp) != 0u) m_row = (m_row + count - 1u) % count;
    if ((repeated & sdk::kInputDown) != 0u) m_row = (m_row + 1u) % count;
    if ((pressed & sdk::kInputConfirm) != 0u) {
        (void)BarterManilloOffer(m_row, content, inventory, roster);
    }
}

void ShopController::TickInoculationMember(u32 repeated, u32 pressed, const party::PartyRoster* roster) {
    if ((pressed & sdk::kInputCancel) != 0u) {
        Close();
        return;
    }
    if (roster == nullptr || roster->active_members.empty()) return;
    const usize count = roster->active_members.size();
    if (m_inoc_member_idx >= count) m_inoc_member_idx = 0u;
    if ((repeated & sdk::kInputUp) != 0u) m_inoc_member_idx = (m_inoc_member_idx + count - 1u) % count;
    if ((repeated & sdk::kInputDown) != 0u) m_inoc_member_idx = (m_inoc_member_idx + 1u) % count;
    if ((pressed & sdk::kInputConfirm) == 0u) return;
    const auto* ch = roster->Find(roster->active_members[m_inoc_member_idx]);
    if (ch == nullptr) return;
    if (GetCharacterInoculation(*ch) != 0u) {
        m_status = "Already inoculated.";
        return;
    }
    m_inoc_type = InoculationType::Fire;
    m_mode = ShopMode::InoculationType;
    m_status = std::format("Select resistance ({} Z).", InoculationCost(*ch));
}

void ShopController::TickInoculationType(u32 repeated, u32 pressed, const party::Inventory& inventory,
                                         const party::PartyRoster* roster) {
    if ((pressed & sdk::kInputCancel) != 0u) {
        m_mode = ShopMode::InoculationMember;
        return;
    }
    constexpr auto kTypeCount = static_cast<usize>(InoculationType::Count);
    auto idx = static_cast<usize>(m_inoc_type);
    if ((repeated & sdk::kInputUp) != 0u) idx = (idx + kTypeCount - 1u) % kTypeCount;
    if ((repeated & sdk::kInputDown) != 0u) idx = (idx + 1u) % kTypeCount;
    m_inoc_type = static_cast<InoculationType>(idx);
    if ((pressed & sdk::kInputConfirm) == 0u || roster == nullptr ||
        m_inoc_member_idx >= roster->active_members.size()) {
        return;
    }
    const auto* ch = roster->Find(roster->active_members[m_inoc_member_idx]);
    if (ch == nullptr) return;
    const i64 cost = InoculationCost(*ch);
    if (inventory.currency < cost) {
        m_status = std::format("Not enough Zenny ({} Z required).", cost);
        return;
    }
    m_confirm_yes = true;
    m_mode = ShopMode::InoculationConfirm;
    m_status = std::format("Inoculate {} for {} Z?", InoculationName(m_inoc_type), cost);
}

void ShopController::TickInoculationConfirm(u32 repeated, u32 pressed, party::Inventory& inventory,
                                            party::PartyRoster* roster) {
    if (((repeated | pressed) & (sdk::kInputUp | sdk::kInputDown | sdk::kInputLeft | sdk::kInputRight)) != 0u) {
        m_confirm_yes = !m_confirm_yes;
        return;
    }
    if ((pressed & sdk::kInputCancel) != 0u) {
        m_mode = ShopMode::InoculationType;
        return;
    }
    if ((pressed & sdk::kInputConfirm) == 0u) return;
    if (m_confirm_yes && roster != nullptr && m_inoc_member_idx < roster->active_members.size()) {
        if (auto* ch = roster->Find(roster->active_members[m_inoc_member_idx])) {
            if (ApplyInoculation(*ch, m_inoc_type, inventory)) {
                m_status = std::format("Inoculated against {} (+2 resist)!", InoculationName(m_inoc_type));
            } else {
                m_status = "Inoculation failed.";
            }
        }
    }
    m_mode = ShopMode::InoculationMember;
}

void ShopController::TickConfirm(u32 repeated, u32 pressed, const GameContent& content, party::Inventory& inventory) {
    (void)repeated;
    if ((pressed & (sdk::kInputUp | sdk::kInputDown | sdk::kInputLeft | sdk::kInputRight)) != 0u) {
        m_confirm_yes = !m_confirm_yes;
        return;
    }
    if ((pressed & sdk::kInputCancel) != 0u) {
        m_mode = ShopMode::Quantity;
        return;
    }
    if ((pressed & sdk::kInputConfirm) != 0u) {
        if (m_confirm_yes && m_row < m_listings.size()) {
            const ShopListing& entry = m_listings[m_row];
            if (m_side == ShopSide::Buy) {
                if (BuyItem(entry.item_id, m_quantity, content, inventory) && entry.offer_equip) {
                    m_equip_prompt_open = true;
                    m_equip_prompt_yes = true;
                    m_equip_member_idx = 0u;
                    m_last_bought_item_id = entry.item_id;
                    m_last_bought_category = entry.category;
                    m_last_bought_slot = entry.slot;
                    m_status = "Bought! Equip now?";
                }
            } else {
                (void)SellItem(entry.item_id, m_quantity, content, inventory);
                RebuildSellListings(content, inventory);
            }
        }
        m_mode = m_side == ShopSide::Buy ? ShopMode::Buy : ShopMode::Sell;
    }
}

void ShopController::Tick(u32 repeated, u32 pressed, const GameContent& content, party::Inventory& inventory) {
    Tick(repeated, pressed, content, inventory, nullptr);
}

void ShopController::Tick(u32 repeated, u32 pressed, const GameContent& content, party::Inventory& inventory,
                          party::PartyRoster* roster) {
    if (m_equip_prompt_open) {
        TickEquipPrompt(repeated, pressed, content, inventory, roster);
        return;
    }
    struct ShopTickCtx {
        ShopController* self = nullptr;
        u32 repeated = 0u;
        u32 pressed = 0u;
        const GameContent* content = nullptr;
        party::Inventory* inventory = nullptr;
        party::PartyRoster* roster = nullptr;
    };
    using ShopModeHandler = void (*)(ShopTickCtx&);
    constexpr std::array<ShopModeHandler, kShopModeCount> kModeHandlers{{
        nullptr,
        [](ShopTickCtx& c) { c.self->TickRoot(c.repeated, c.pressed, *c.content, *c.inventory); },
        [](ShopTickCtx& c) { c.self->TickList(c.repeated, c.pressed, *c.content, *c.inventory); },
        [](ShopTickCtx& c) { c.self->TickList(c.repeated, c.pressed, *c.content, *c.inventory); },
        [](ShopTickCtx& c) { c.self->TickQuantity(c.repeated, c.pressed, *c.inventory); },
        [](ShopTickCtx& c) { c.self->TickConfirm(c.repeated, c.pressed, *c.content, *c.inventory); },
        [](ShopTickCtx& c) { c.self->TickManilloBarter(c.repeated, c.pressed, *c.content, *c.inventory, c.roster); },
        [](ShopTickCtx& c) { c.self->TickInoculationMember(c.repeated, c.pressed, c.roster); },
        [](ShopTickCtx& c) { c.self->TickInoculationType(c.repeated, c.pressed, *c.inventory, c.roster); },
        [](ShopTickCtx& c) { c.self->TickInoculationConfirm(c.repeated, c.pressed, *c.inventory, c.roster); },
    }};
    ShopTickCtx ctx{
        .self = this,
        .repeated = repeated,
        .pressed = pressed,
        .content = &content,
        .inventory = &inventory,
        .roster = roster,
    };
    (void)DispatchByteFrom(kModeHandlers, 0u, static_cast<usize>(m_mode), ctx);
}

namespace {} // namespace

} // namespace bof3::menu
