#include "shop/shop_screen.hpp"

#include "scripting/formula_bridge.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <format>
#include <limits>
#include <utility>

namespace bof3 {
namespace {

constexpr u32 kMaxPurchaseQty = 99u;
constexpr usize kTabCount = std::to_underlying(ShopTab::Count);
constexpr std::array<StrView, kTabCount> kShopTabs = {{"All", "Wpn", "Arm", "Acc", "Item"}};
constexpr f32 kWinX = 12.0f;
constexpr f32 kWinY = 12.0f;
constexpr f32 kWinW = 296.0f;
constexpr f32 kWinH = 216.0f;
constexpr f32 kFontPx = 9.0f;
constexpr f32 kRowStepPx = 14.0f;
constexpr u32 kAccessorySlot = 3u;
constexpr usize kRootOptionCount = 3u;
constexpr usize kMaxVisibleListings = 10u;
constexpr u32 kShopWindowLayer = 14u;
constexpr u32 kShopTabsLayer = 15u;
constexpr u32 kShopTextLayer = 20u;
constexpr u32 kShopQtyLayer = 21u;
constexpr u32 kShopCursorLayer = 22u;
constexpr f32 kTabsPad = 4.0f;
constexpr f32 kTabsWidthPad = 8.0f;
constexpr f32 kTabsHeight = 16.0f;
constexpr f32 kZennyX = 20.0f;
constexpr f32 kZennyY = 36.0f;
constexpr f32 kRootStartY = 60.0f;
constexpr f32 kRootStepY = 18.0f;
constexpr f32 kRootCursorX = 22.0f;
constexpr f32 kRootTextX = 34.0f;
constexpr f32 kListStartY = 56.0f;
constexpr f32 kListCursorX = 18.0f;
constexpr f32 kListTextX = 30.0f;
constexpr f32 kPreviewX = 200.0f;
constexpr f32 kPreviewRow1Y = 60.0f;
constexpr f32 kPreviewRow2Y = 74.0f;
constexpr f32 kQtyY = 150.0f;
constexpr f32 kStatusY = 208.0f;

void RenderEquipDeltaPreview(ChromeDrawBuffer& out, const ViewportCanvas& canvas, const SkinPalette& pal,
                             const GameContent& content, const Item& item, const entt::registry* reg,
                             entt::entity preview_member) {
    if (item.slot == 0u || reg == nullptr || preview_member == entt::null) return;
    const auto d = FieldMenu::PreviewEquipDelta(*reg, preview_member, item, item.slot, &content);
    DrawChromeText(out, canvas, kPreviewX, kPreviewRow1Y, kFontPx, std::format("PWR {:+} DEF {:+}", d.power, d.defense),
                   pal.text, kShopTextLayer);
    DrawChromeText(out, canvas, kPreviewX, kPreviewRow2Y, kFontPx,
                   std::format("AGL {:+} INT {:+}", d.agility, d.intelligence), pal.text, kShopTextLayer);
}

void RenderRootOptions(ChromeDrawBuffer& out, const ViewportCanvas& canvas, const SkinPalette& pal, usize root_row) {
    constexpr std::array<cstr, kRootOptionCount> kOpts = {"Buy", "Sell", "Exit"};
    for (usize i = 0u; i < kOpts.size(); ++i) {
        const f32 y = kRootStartY + static_cast<f32>(i) * kRootStepY;
        if (i == root_row) DrawChromeCursor(out, canvas, kRootCursorX, y, kFontPx, pal.accent, kShopCursorLayer);
        DrawChromeText(out, canvas, kRootTextX, y, kFontPx, kOpts[i], i == root_row ? pal.accent : pal.text,
                       kShopTextLayer);
    }
}

void RenderShopListings(ChromeDrawBuffer& out, const ViewportCanvas& canvas, const SkinPalette& pal,
                        const GameContent& content, Span<const ShopListing> listings, usize selected_row,
                        const entt::registry* reg, entt::entity preview_member) {
    const usize limit = std::min(listings.size(), kMaxVisibleListings);
    for (usize i = 0u; i < limit; ++i) {
        const auto& row = listings[i];
        const Item* item = nullptr;
        for (const auto& candidate : content.items) {
            if (candidate.id == row.item_id) {
                item = &candidate;
                break;
            }
        }
        const f32 y = kListStartY + static_cast<f32>(i) * kRowStepPx;
        const bool selected = (i == selected_row);
        if (selected) DrawChromeCursor(out, canvas, kListCursorX, y, kFontPx, pal.accent, kShopCursorLayer);
        const Str line = std::format("{}  {}z", item != nullptr ? item->name : "?", row.unit_price);
        DrawChromeText(out, canvas, kListTextX, y, kFontPx, line, selected ? pal.accent : pal.text, kShopTextLayer);
        if (selected && item != nullptr) {
            RenderEquipDeltaPreview(out, canvas, pal, content, *item, reg, preview_member);
        }
    }
}

[[nodiscard]] const Item* LookupItem(const GameContent& content, u32 item_id) noexcept {
    for (const auto& item : content.items) {
        if (item.id == item_id) return &item;
    }
    return nullptr;
}

[[nodiscard]] bool MatchesTab(const Item& item, ShopTab tab) noexcept {
    switch (tab) {
    case ShopTab::All:
        return true;
    case ShopTab::Weapons:
        return item.slot == 1u;
    case ShopTab::Armor:
        return item.slot == 2u;
    case ShopTab::Accessories:
        return item.slot == kAccessorySlot;
    case ShopTab::Items:
        return item.slot == 0u;
    case ShopTab::Count:
        break;
    }
    return true;
}

[[nodiscard]] const Item* FindItemByStackID(const GameContent& content, core::StrID id) noexcept {
    for (const auto& item : content.items) {
        if (core::StrID{std::format("item.{}", item.id)} == id || core::StrID{item.name} == id) {
            return &item;
        }
    }
    return nullptr;
}

[[nodiscard]] usize StepList(usize cur, usize count, u32 repeated) noexcept {
    if (count == 0u) return 0u;
    usize next = std::min(cur, count - 1u);
    if ((repeated & openbof::kInputUp) != 0u) next = (next + count - 1u) % count;
    if ((repeated & openbof::kInputDown) != 0u) next = (next + 1u) % count;
    return next;
}

} // namespace

void ShopScreen::Open(u32 store_index, const GameContent& content, const ShopConfig& config, entt::dispatcher* bus,
                      const sim::RulePipelineRegistry* rules) {
    m_store_index = store_index;
    m_config = config;
    m_tab = ShopTab::All;
    m_side = ShopSide::Buy;
    m_root_row = 0u;
    m_row = 0u;
    m_quantity = 1u;
    m_confirm_yes = true;
    m_status.clear();
    m_mode = ShopMode::Root;
    RebuildListings(content, rules);
    if (bus != nullptr) {
        bus->trigger(ShopOpened{store_index});
    }
}

void ShopScreen::Close() noexcept {
    m_mode = ShopMode::Closed;
    m_listings.clear();
}

void ShopScreen::SetTab(ShopTab tab, const GameContent& content, const sim::RulePipelineRegistry* rules) {
    m_tab = tab;
    m_row = 0u;
    RebuildListings(content, rules);
}

void ShopScreen::RebuildListings(const GameContent& content, const sim::RulePipelineRegistry* rules) {
    m_listings.clear();
    if (m_store_index >= content.stores.size()) return;
    const u32 pct = ShopPricePercent(m_config.discounts);
    for (const auto& [slot_cat, item_id] : content.stores[m_store_index].slots) {
        const Item* item = LookupItem(content, item_id);
        if (item == nullptr || !MatchesTab(*item, m_tab)) continue;
        const i64 base_price = ShopBuyPrice(item->price, pct);
        if (base_price <= 0) continue;
        const i64 price = std::max<i64>(0, static_cast<i64>(std::llround(scripting::EvaluateShopBuyPrice(
                                               rules, static_cast<f64>(base_price), item->id, m_store_index))));
        const bool is_gear = (item->slot != 0u);
        const bool fishing_gear = (slot_cat == 4u);
        m_listings.push_back({item->id, item->category, item->slot, price,
                              ShopOfferEquip(m_config.offers_equip_on_buy, is_gear, fishing_gear)});
    }
}

void ShopScreen::RebuildSellListings(const GameContent& content, const systems::Inventory& inventory,
                                     const sim::RulePipelineRegistry* rules) {
    m_listings.clear();
    for (const auto& stack : inventory.stacks) {
        const Item* item = FindItemByStackID(content, stack.item_id);
        if (item == nullptr || !MatchesTab(*item, m_tab)) continue;
        const i64 base_resale = ShopSellPrice(item->price, item->category, item->id, m_config.antique_buyer);
        if (base_resale < 0) continue;
        const i64 resale = std::max<i64>(
            0, static_cast<i64>(std::llround(scripting::EvaluateShopSellPrice(
                   rules, static_cast<f64>(base_resale), item->id, m_store_index, m_config.antique_buyer))));
        m_listings.push_back({item->id, item->category, item->slot, resale, false});
    }
}

bool ShopScreen::BuyItem(u32 item_id, u32 quantity, const GameContent& content, systems::Inventory& inventory,
                         const sim::RulePipelineRegistry* rules) {
    if (quantity == 0u || m_store_index >= content.stores.size()) return false;
    bool in_store = false;
    for (const auto& [cat, sid] : content.stores[m_store_index].slots) {
        (void)cat;
        if (sid == item_id) {
            in_store = true;
            break;
        }
    }
    if (!in_store) {
        m_status = "Not stocked";
        return false;
    }
    const Item* item = LookupItem(content, item_id);
    if (item == nullptr) return false;
    const i64 base_unit = ShopBuyPrice(item->price, ShopPricePercent(m_config.discounts));
    if (base_unit <= 0) return false;
    const i64 unit = std::max<i64>(0, static_cast<i64>(std::llround(scripting::EvaluateShopBuyPrice(
                                          rules, static_cast<f64>(base_unit), item->id, m_store_index))));
    const i64 total = unit <= std::numeric_limits<i32>::max()
                          ? -ShopTradeDelta(ShopSide::Buy, static_cast<i32>(unit), quantity)
                          : unit * static_cast<i64>(quantity);
    if (inventory.currency < total) {
        m_status = "Not enough zenny";
        return false;
    }
    inventory.currency -= total;
    (void)systems::AddStack(inventory, core::StrID{std::format("item.{}", item->id)}, static_cast<i64>(quantity));
    m_status = std::format("Bought {} x{}", item->name, quantity);
    return true;
}

bool ShopScreen::SellItem(u32 item_id, u32 quantity, const GameContent& content, systems::Inventory& inventory,
                          const sim::RulePipelineRegistry* rules) {
    if (quantity == 0u) return false;
    const Item* item = LookupItem(content, item_id);
    if (item == nullptr) return false;
    const core::StrID key{std::format("item.{}", item->id)};
    if (!systems::RemoveStack(inventory, key, static_cast<i64>(quantity))) {
        m_status = "Not owned";
        return false;
    }
    const i64 base_unit = ShopSellPrice(item->price, item->category, item->id, m_config.antique_buyer);
    const i64 unit =
        std::max<i64>(0, static_cast<i64>(std::llround(scripting::EvaluateShopSellPrice(
                             rules, static_cast<f64>(base_unit), item->id, m_store_index, m_config.antique_buyer))));
    const i64 payout = unit <= std::numeric_limits<i32>::max()
                           ? ShopTradeDelta(ShopSide::Sell, static_cast<i32>(unit), quantity)
                           : unit * static_cast<i64>(quantity);
    inventory.currency += payout;
    m_status = std::format("Sold {} x{}", item->name, quantity);
    return true;
}

void ShopScreen::TickRoot(u32 repeated, u32 pressed, const GameContent& content, const systems::Inventory& inventory,
                          const sim::RulePipelineRegistry* rules) {
    m_root_row = StepList(m_root_row, kRootOptionCount, repeated);
    if ((pressed & openbof::kInputCancel) != 0u) {
        Close();
        return;
    }
    if ((pressed & openbof::kInputConfirm) == 0u) return;
    if (m_root_row == 0u) {
        m_side = ShopSide::Buy;
        m_row = 0u;
        RebuildListings(content, rules);
        m_mode = ShopMode::Buy;
    } else if (m_root_row == 1u) {
        m_side = ShopSide::Sell;
        m_row = 0u;
        RebuildSellListings(content, inventory, rules);
        m_mode = ShopMode::Sell;
    } else {
        Close();
    }
}

void ShopScreen::TickList(u32 repeated, u32 pressed, const GameContent& content, const systems::Inventory& inventory,
                          const sim::RulePipelineRegistry* rules) {
    if ((pressed & openbof::kInputCancel) != 0u) {
        m_mode = ShopMode::Root;
        return;
    }
    if ((pressed & openbof::kInputNext) != 0u || (pressed & openbof::kInputPrevious) != 0u) {
        const i32 dir = (pressed & openbof::kInputNext) != 0u ? 1 : -1;
        m_tab = static_cast<ShopTab>((std::to_underlying(m_tab) + kTabCount + static_cast<usize>(dir)) % kTabCount);
        m_row = 0u;
        if (m_side == ShopSide::Buy) {
            RebuildListings(content, rules);
        } else {
            RebuildSellListings(content, inventory, rules);
        }
        return;
    }
    m_row = StepList(m_row, m_listings.size(), repeated);
    if ((pressed & openbof::kInputConfirm) != 0u && m_row < m_listings.size()) {
        m_quantity = 1u;
        m_mode = ShopMode::Quantity;
    }
}

void ShopScreen::TickQuantity(u32 repeated, u32 pressed) {
    if ((pressed & openbof::kInputCancel) != 0u) {
        m_mode = m_side == ShopSide::Buy ? ShopMode::Buy : ShopMode::Sell;
        return;
    }
    if ((repeated & openbof::kInputRight) != 0u && m_quantity < kMaxPurchaseQty) ++m_quantity;
    if ((repeated & openbof::kInputLeft) != 0u && m_quantity > 1u) --m_quantity;
    if ((pressed & openbof::kInputConfirm) != 0u) {
        m_confirm_yes = true;
        m_mode = ShopMode::Confirm;
    }
}

void ShopScreen::TickConfirm(u32 repeated, u32 pressed, const GameContent& content, systems::Inventory& inventory,
                             const sim::RulePipelineRegistry* rules) {
    const bool horiz = (repeated & (openbof::kInputLeft | openbof::kInputRight)) != 0u;
    if (horiz) m_confirm_yes = !m_confirm_yes;
    const enum ShopReply reply = bof3::ShopReply(m_confirm_yes, (pressed & openbof::kInputConfirm) != 0u,
                                                 (pressed & openbof::kInputCancel) != 0u);
    if (reply == ShopReply::Reject) {
        m_mode = m_side == ShopSide::Buy ? ShopMode::Buy : ShopMode::Sell;
        return;
    }
    if (reply == ShopReply::Accept && m_row < m_listings.size()) {
        const auto& listing = m_listings[m_row];
        if (m_side == ShopSide::Buy) {
            (void)BuyItem(listing.item_id, m_quantity, content, inventory, rules);
            m_mode = ShopMode::Buy;
        } else {
            (void)SellItem(listing.item_id, m_quantity, content, inventory, rules);
            RebuildSellListings(content, inventory, rules);
            m_row = std::min(m_row, m_listings.empty() ? 0u : m_listings.size() - 1u);
            m_mode = ShopMode::Sell;
        }
    }
}

void ShopScreen::Tick(u32 repeated, u32 pressed, const GameContent& content, systems::Inventory& inventory,
                      entt::registry*, entt::entity, const sim::RulePipelineRegistry* rules) {
    switch (m_mode) {
    case ShopMode::Closed:
        break;
    case ShopMode::Root:
        TickRoot(repeated, pressed, content, inventory, rules);
        break;
    case ShopMode::Buy:
    case ShopMode::Sell:
        TickList(repeated, pressed, content, inventory, rules);
        break;
    case ShopMode::Quantity:
        TickQuantity(repeated, pressed);
        break;
    case ShopMode::Confirm:
        TickConfirm(repeated, pressed, content, inventory, rules);
        break;
    }
}

void ShopScreen::Render(ChromeDrawBuffer& out, WindowSkin skin, const ViewportCanvas& canvas,
                        const GameContent& content, const systems::Inventory& inventory, const entt::registry* reg,
                        entt::entity preview_member) const {
    if (m_mode == ShopMode::Closed) return;
    const SkinPalette pal = LookupSkinPalette(skin);
    DrawChromeWindow(out, skin, canvas, {kWinX, kWinY, kWinW, kWinH}, kShopWindowLayer);
    DrawChromeTabs(out, skin, canvas, {kWinX + kTabsPad, kWinY + kTabsPad, kWinW - kTabsWidthPad, kTabsHeight},
                   kShopTabs, std::to_underlying(m_tab), kShopTabsLayer);
    DrawChromeText(out, canvas, kZennyX, kZennyY, kFontPx, std::format("Zenny: {}", inventory.currency), pal.accent,
                   kShopTextLayer);

    if (m_mode == ShopMode::Root) {
        RenderRootOptions(out, canvas, pal, m_root_row);
    } else {
        RenderShopListings(out, canvas, pal, content, m_listings, m_row, reg, preview_member);
    }

    if (m_mode == ShopMode::Quantity || m_mode == ShopMode::Confirm) {
        DrawChromeText(out, canvas, kPreviewX, kQtyY, kFontPx, std::format("Qty: {}", m_quantity), pal.accent,
                       kShopQtyLayer);
    }
    if (!m_status.empty()) {
        DrawChromeText(out, canvas, kZennyX, kStatusY, kFontPx, m_status, pal.accent, kShopTextLayer);
    }
}

} // namespace bof3
