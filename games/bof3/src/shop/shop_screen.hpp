#pragma once

#include <bof3/events.hpp>
#include <bof3/schema/content.hpp>
#include <bof3/shop_prices.hpp>
#include <bof3/systems/inventory.hpp>
#include <bof3/types.hpp>

#include "menu/field_menu.hpp"
#include "menu/window_chrome.hpp"

#include <entt/entity/registry.hpp>
#include <entt/signal/dispatcher.hpp>
#include <vector>

namespace sim {
class RulePipelineRegistry;
}

namespace bof3 {

using namespace core;

enum class ShopTab : u8 {
    All = 0,
    Weapons,
    Armor,
    Accessories,
    Items,
    Count,
};

enum class ShopMode : u8 {
    Closed = 0,
    Root,
    Buy,
    Sell,
    Quantity,
    Confirm,
};

struct ShopListing {
    u32 item_id = 0u;
    u32 category = 0u;
    u32 slot = 0u;
    i64 unit_price = 0;
    bool offer_equip = false;
};

struct ShopConfig {
    bool antique_buyer = false;
    bool offers_equip_on_buy = true;
    ShopDiscounts discounts{};
};

// Real shop reading GameContent::stores and GameContent::items (no hardcoded Herb stock).
class ShopScreen {
public:
    void Open(u32 store_index, const GameContent& content, const ShopConfig& config = {},
              entt::dispatcher* bus = nullptr, const sim::RulePipelineRegistry* rules = nullptr);
    void Close() noexcept;

    [[nodiscard]] bool IsOpen() const noexcept { return m_mode != ShopMode::Closed; }
    [[nodiscard]] ShopMode Mode() const noexcept { return m_mode; }
    [[nodiscard]] ShopTab ActiveTab() const noexcept { return m_tab; }
    [[nodiscard]] u32 StoreIndex() const noexcept { return m_store_index; }
    [[nodiscard]] u32 Quantity() const noexcept { return m_quantity; }
    [[nodiscard]] usize SelectedRow() const noexcept { return m_row; }
    [[nodiscard]] const Str& StatusText() const noexcept { return m_status; }
    [[nodiscard]] Span<const ShopListing> Listings() const noexcept { return m_listings; }

    void SetTab(ShopTab tab, const GameContent& content, const sim::RulePipelineRegistry* rules = nullptr);
    void Tick(u32 repeated, u32 pressed, const GameContent& content, systems::Inventory& inventory,
              entt::registry* reg = nullptr, entt::entity preview_member = entt::null,
              const sim::RulePipelineRegistry* rules = nullptr);
    void Render(ChromeDrawBuffer& out, WindowSkin skin, const ViewportCanvas& canvas, const GameContent& content,
                const systems::Inventory& inventory, const entt::registry* reg = nullptr,
                entt::entity preview_member = entt::null) const;

    [[nodiscard]] bool BuyItem(u32 item_id, u32 quantity, const GameContent& content, systems::Inventory& inventory,
                               const sim::RulePipelineRegistry* rules = nullptr);
    [[nodiscard]] bool SellItem(u32 item_id, u32 quantity, const GameContent& content, systems::Inventory& inventory,
                                const sim::RulePipelineRegistry* rules = nullptr);

private:
    void RebuildListings(const GameContent& content, const sim::RulePipelineRegistry* rules);
    void RebuildSellListings(const GameContent& content, const systems::Inventory& inventory,
                             const sim::RulePipelineRegistry* rules);
    void TickRoot(u32 repeated, u32 pressed, const GameContent& content, const systems::Inventory& inventory,
                  const sim::RulePipelineRegistry* rules);
    void TickList(u32 repeated, u32 pressed, const GameContent& content, const systems::Inventory& inventory,
                  const sim::RulePipelineRegistry* rules);
    void TickQuantity(u32 repeated, u32 pressed);
    void TickConfirm(u32 repeated, u32 pressed, const GameContent& content, systems::Inventory& inventory,
                     const sim::RulePipelineRegistry* rules);

    ShopMode m_mode = ShopMode::Closed;
    ShopTab m_tab = ShopTab::All;
    ShopSide m_side = ShopSide::Buy;
    ShopConfig m_config{};
    u32 m_store_index = 0u;
    usize m_root_row = 0u;
    usize m_row = 0u;
    u32 m_quantity = 1u;
    bool m_confirm_yes = true;
    std::vector<ShopListing> m_listings{};
    Str m_status{};
};

} // namespace bof3
