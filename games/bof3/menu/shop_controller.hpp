#pragma once

// Interactive retail ShopController (namespace bof3::menu):
// Root -> Buy/Sell -> Quantity -> Confirm state machine reading real GameContent::stores & items.

#include <bof3/menu/camp_menu.hpp>
#include <bof3/rules/events.hpp>
#include <bof3/rules/shop_prices.hpp>
#include <bof3/rules/systems/inventory.hpp>
#include <bof3/rules/types.hpp>
#include <bof3/schema/content.hpp>
#include <bof3/ui/retail_ui_presenter.hpp>
#include <openbof/contract.hpp>

#include <entt/entity/registry.hpp>
#include <entt/signal/dispatcher.hpp>
#include <vector>

namespace bof3::menu {

using namespace core;

enum class ShopTab : u8 {
    All = 0,
    Weapons = 1,
    Armor = 2,
    Accessories = 3,
    Items = 4,
    Count = 5,
};

enum class ShopMode : u8 {
    Closed = 0,
    Root = 1,
    Buy = 2,
    Sell = 3,
    Quantity = 4,
    Confirm = 5,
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

class ShopController {
public:
    void Open(u32 store_index, const GameContent& content, const ShopConfig& config = {},
              entt::dispatcher* bus = nullptr);
    void Close() noexcept;

    [[nodiscard]] bool IsOpen() const noexcept { return m_mode != ShopMode::Closed; }
    [[nodiscard]] ShopMode Mode() const noexcept { return m_mode; }
    [[nodiscard]] ShopTab ActiveTab() const noexcept { return m_tab; }
    [[nodiscard]] u32 StoreIndex() const noexcept { return m_store_index; }
    [[nodiscard]] u32 Quantity() const noexcept { return m_quantity; }
    [[nodiscard]] usize SelectedRow() const noexcept { return m_row; }
    [[nodiscard]] const Str& StatusText() const noexcept { return m_status; }
    [[nodiscard]] Span<const ShopListing> Listings() const noexcept { return m_listings; }

    void SetTab(ShopTab tab, const GameContent& content);
    void Tick(u32 repeated, u32 pressed, const GameContent& content, systems::Inventory& inventory);

    // Renders retail textured Shop windows (Header, Zenny, Root/Buy/Sell/Quantity/Confirm) with white-glove cursor.
    void Render(const ui::RetailUiPresenter& presenter, ui::UiDrawBatch& out, const GameContent& content,
                const systems::Inventory& inventory, ui::WindowSkin skin, u32 tick, u32 viewport_w = 640u,
                u32 viewport_h = 480u) const;

    [[nodiscard]] bool BuyItem(u32 item_id, u32 quantity, const GameContent& content, systems::Inventory& inventory);
    [[nodiscard]] bool SellItem(u32 item_id, u32 quantity, const GameContent& content, systems::Inventory& inventory);

    [[nodiscard]] static core::StrID ItemStackId(u32 category, u32 item_id);

private:
    void RebuildBuyListings(const GameContent& content);
    void RebuildSellListings(const GameContent& content, const systems::Inventory& inventory);
    void TickRoot(u32 repeated, u32 pressed, const GameContent& content, const systems::Inventory& inventory);
    void TickList(u32 repeated, u32 pressed, const GameContent& content, const systems::Inventory& inventory);
    void TickQuantity(u32 repeated, u32 pressed);
    void TickConfirm(u32 repeated, u32 pressed, const GameContent& content, systems::Inventory& inventory);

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

} // namespace bof3::menu
