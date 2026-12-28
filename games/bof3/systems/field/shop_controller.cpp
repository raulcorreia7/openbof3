#include "shop_controller.hpp"

#include <bof3/systems/core/catalog_view.hpp>

#include <algorithm>
#include <ankerl/unordered_dense.h>
#include <format>

namespace bof3::menu {
namespace {

constexpr u32 kMaxBuyQuantity = 99u;
constexpr usize kRootMenuRows = 3u;
constexpr u32 kCategoryWeapon = 1u;
constexpr u32 kCategoryArmor = 2u;
constexpr u32 kCategoryAccessory = 3u;
constexpr u32 kCategoryConsumable = 0u;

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

[[nodiscard]] i64 ComputeUnitPrice(const Item& item, ShopSide side, const ShopConfig& cfg) noexcept {
    const ShopPrices pricing{};
    const i64 base = std::max<i64>(1, static_cast<i64>(item.price));
    if (side == ShopSide::Buy) {
        const u32 pct = pricing.percent(cfg.discounts);
        return std::max<i64>(1, pricing.buy(base, pct));
    }
    return std::max<i64>(1, pricing.sell(base, item.category, item.id, cfg.antique_buyer));
}

} // namespace

core::StrID ShopController::ItemStackId(u32 category, u32 item_id) {
    const Str key = std::format("item.{}.{}", category, item_id);
    return core::StrID(key);
}

void ShopController::Open(u32 store_index, const GameContent& content, const ShopConfig& config, sim::EventBus* bus,
                          const core::CatalogView* catalog) {
    m_store_index = store_index;
    m_config = config;
    if (catalog != nullptr) m_catalog = catalog;
    m_mode = ShopMode::Root;
    m_tab = ShopTab::All;
    m_side = ShopSide::Buy;
    m_root_row = 0u;
    m_row = 0u;
    m_quantity = 1u;
    m_confirm_yes = true;
    m_status = "Welcome! How can I help you?";
    RebuildBuyListings(content);
    if (bus != nullptr) {
        bus->Trigger<ShopOpened>(ShopOpened{store_index});
    }
}

void ShopController::Close() noexcept {
    m_mode = ShopMode::Closed;
    m_listings.clear();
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
    for (const auto& [category, item_id] : store->slots) {
        const auto item = view.ResolveItem(item_id);
        if (!item.has_value() || !MatchesTab(*item, m_tab)) continue;
        m_listings.push_back(ShopListing{
            .item_id = item->id,
            .category = category != 0u ? category : item->category,
            .slot = item->slot,
            .unit_price = ComputeUnitPrice(*item, ShopSide::Buy, m_config),
            .offer_equip = m_config.offers_equip_on_buy && item->category != kCategoryConsumable,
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

bool ShopController::BuyItem(u32 item_id, u32 quantity, const GameContent& content, party::Inventory& inventory) {
    if (quantity == 0u) return false;
    const core::CatalogView view = ResolveShopCatalog(content, m_catalog);
    const auto item = view.ResolveItem(item_id);
    if (!item.has_value()) return false;
    const i64 total_cost = ComputeUnitPrice(*item, ShopSide::Buy, m_config) * static_cast<i64>(quantity);
    if (inventory.currency < total_cost) {
        m_status = "Not enough Zenny.";
        return false;
    }
    inventory.currency -= total_cost;
    const core::StrID stack_id = ItemStackId(item->category, item->id);
    (void)party::AddStack(inventory, stack_id, static_cast<i64>(quantity));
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
    inventory.currency += payout;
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

void ShopController::TickQuantity(u32 repeated, u32 pressed) {
    if ((pressed & sdk::kInputCancel) != 0u) {
        m_mode = m_side == ShopSide::Buy ? ShopMode::Buy : ShopMode::Sell;
        return;
    }
    if ((repeated & (sdk::kInputUp | sdk::kInputRight)) != 0u && m_quantity < kMaxBuyQuantity) ++m_quantity;
    if ((repeated & (sdk::kInputDown | sdk::kInputLeft)) != 0u && m_quantity > 1u) --m_quantity;
    if ((pressed & sdk::kInputConfirm) != 0u) {
        m_confirm_yes = true;
        m_mode = ShopMode::Confirm;
    }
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
                (void)BuyItem(entry.item_id, m_quantity, content, inventory);
            } else {
                (void)SellItem(entry.item_id, m_quantity, content, inventory);
                RebuildSellListings(content, inventory);
            }
        }
        m_mode = m_side == ShopSide::Buy ? ShopMode::Buy : ShopMode::Sell;
    }
}

void ShopController::Tick(u32 repeated, u32 pressed, const GameContent& content, party::Inventory& inventory) {
    switch (m_mode) {
    case ShopMode::Closed:
        break;
    case ShopMode::Root:
        TickRoot(repeated, pressed, content, inventory);
        break;
    case ShopMode::Buy:
    case ShopMode::Sell:
        TickList(repeated, pressed, content, inventory);
        break;
    case ShopMode::Quantity:
        TickQuantity(repeated, pressed);
        break;
    case ShopMode::Confirm:
        TickConfirm(repeated, pressed, content, inventory);
        break;
    }
}

namespace {} // namespace

} // namespace bof3::menu
