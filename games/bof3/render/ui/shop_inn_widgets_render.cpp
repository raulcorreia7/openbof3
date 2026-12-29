#include <bof3/assets/schema/content.hpp>
#include <bof3/render/ui/retail_ui_presenter.hpp>
#include <bof3/render/ui/widgets_render.hpp>
#include <bof3/systems/core/types.hpp>
#include <bof3/systems/field/camp_menu.hpp>
#include <bof3/systems/field/inn_controller.hpp>
#include <bof3/systems/field/shop_controller.hpp>
#include <bof3/systems/party/inventory.hpp>
#include <bof3/systems/party/party.hpp>

#include "widgets_internal.hpp"

#include <algorithm>
#include <array>

namespace bof3::ui {

[[nodiscard]] bool ShouldRenderNativeUiScreen(::core::u32 screen_bit) noexcept;

namespace {

using namespace ::core;

constexpr u32 kUiScreenBitShop = 1u << 4u;

constexpr usize kRootMenuRows = 3u;

[[nodiscard]] const Item* FindItemById(const GameContent& content, u32 item_id) noexcept {
    for (const auto& item : content.items) {
        if (item.id == item_id) return &item;
    }
    return nullptr;
}

[[nodiscard]] StrView FindItemName(const GameContent& content, u32 item_id) noexcept {
    if (const Item* it = FindItemById(content, item_id); it != nullptr) return it->name;
    return "Item";
}

void DrawZennyBadge(const RetailUiPresenter& presenter, UiDrawBatch& out, const ViewportCanvas& c, WindowSkin skin,
                    const SkinPalette& pal, i64 currency, u32 viewport_w, u32 viewport_h) {
    constexpr f32 kFontPx = 10.0f;
    constexpr f32 kPadX = 6.0f;
    constexpr f32 kPadY = 3.0f;
    presenter.DrawWindow(out, skin, c,
                         {kRetailZennyWindowX, kRetailZennyWindowY, kRetailZennyWindowW, kRetailZennyWindowH},
                         kDefaultWindowLayer);
    (void)presenter.DrawText(out, c, kRetailZennyWindowX + kPadX, kRetailZennyWindowY + kPadY, kFontPx,
                             FormatStack("{} Z", currency).View(), pal.accent, kDefaultTextLayer, viewport_w,
                             viewport_h);
}

void RenderShopEquipPreview(const RetailUiPresenter& presenter, UiDrawBatch& out, const ViewportCanvas& c,
                            WindowSkin skin, const SkinPalette& pal, const GameContent& content, const Item& item,
                            const party::PartyRoster& roster, const party::Inventory& inventory, u32 viewport_w,
                            u32 viewport_h, u32 tick) {
    constexpr ChromeRect kPreviewRect{214.0f, 62.0f, 86.0f, 62.0f};
    constexpr f32 kSmallFontPx = 6.5f;
    constexpr f32 kTextX = 219.0f;
    constexpr f32 kStartY = 67.0f;
    constexpr f32 kStepY = 18.0f;
    constexpr f32 kDeltaStepX = 20.0f;
    constexpr usize kMaxPreviewMembers = 3u;
    constexpr u32 kMaxCharBit = 32u;
    constexpr u32 kScrollPeriodTicks = 120u;
    constexpr sdk::ColorRGBA kStatUpColor{0.35f, 0.96f, 0.48f, 1.0f};
    constexpr sdk::ColorRGBA kStatDownColor{0.96f, 0.36f, 0.36f, 1.0f};
    presenter.DrawWindow(out, skin, c, kPreviewRect, kDefaultWindowLayer + 1u);
    const auto slot = static_cast<menu::EquipSlot>(std::min<u32>(item.slot, 5u));
    const usize total = roster.active_members.size();
    const usize pages = total > kMaxPreviewMembers ? ((total + kMaxPreviewMembers - 1u) / kMaxPreviewMembers) : 1u;
    const usize page = pages > 1u ? ((tick / kScrollPeriodTicks) % pages) : 0u;
    const usize start = page * kMaxPreviewMembers;
    const usize count = std::min(total - start, kMaxPreviewMembers);
    const auto color_for = [&](i64 val) noexcept -> sdk::ColorRGBA {
        if (val > 0) return kStatUpColor;
        if (val < 0) return kStatDownColor;
        return pal.text;
    };
    for (usize i = 0u; i < count; ++i) {
        const CharacterId m = roster.active_members[start + i];
        const auto* ch = roster.Find(m);
        if (ch == nullptr) continue;
        StrView name = ch->identity.name[0] != '\0' ? StrView{ch->identity.name.data()} : StrView{"Ryu"};
        const u32 char_bit = ch->identity.character_id < kMaxCharBit ? (1u << ch->identity.character_id) : 0u;
        const bool ok = menu::CampMenu::IsItemEligible(item, char_bit);
        const f32 ry = kStartY + static_cast<f32>(i) * kStepY;
        if (!ok) {
            (void)presenter.DrawText(out, c, kTextX, ry, kSmallFontPx, FormatStack("{} --", name).View(), pal.text,
                                     kDefaultTextLayer + 1u, viewport_w, viewport_h);
            continue;
        }
        const auto d = menu::CampMenu::PreviewEquipDelta(roster, m, item, slot, &content, &inventory);
        (void)presenter.DrawText(out, c, kTextX, ry, kSmallFontPx, name, pal.accent, kDefaultTextLayer + 1u, viewport_w,
                                 viewport_h);
        const f32 dy = ry + 8.0f;
        (void)presenter.DrawText(out, c, kTextX, dy, kSmallFontPx, FormatStack("P{:+d}", d.power).View(),
                                 color_for(d.power), kDefaultTextLayer + 1u, viewport_w, viewport_h);
        (void)presenter.DrawText(out, c, kTextX + kDeltaStepX, dy, kSmallFontPx,
                                 FormatStack("D{:+d}", d.defense).View(), color_for(d.defense), kDefaultTextLayer + 1u,
                                 viewport_w, viewport_h);
        (void)presenter.DrawText(out, c, kTextX + kDeltaStepX * 2.0f, dy, kSmallFontPx,
                                 FormatStack("A{:+d}", d.agility).View(), color_for(d.agility), kDefaultTextLayer + 1u,
                                 viewport_w, viewport_h);
        constexpr f32 kIntStatSlot = 3.0f;
        (void)presenter.DrawText(out, c, kTextX + kDeltaStepX * kIntStatSlot, dy, kSmallFontPx,
                                 FormatStack("I{:+d}", d.intelligence).View(), color_for(d.intelligence),
                                 kDefaultTextLayer + 1u, viewport_w, viewport_h);
    }
    if (pages > 1u) {
        constexpr f32 kPageTextX = 282.0f;
        constexpr f32 kPageTextY = 65.0f;
        constexpr f32 kPageFontPx = 6.0f;
        (void)presenter.DrawText(out, c, kPageTextX, kPageTextY, kPageFontPx,
                                 FormatStack("{}/{}", page + 1u, pages).View(), pal.accent, kDefaultTextLayer + 2u,
                                 viewport_w, viewport_h);
    }
}

void RenderShopQuantityAndConfirm(const RetailUiPresenter& presenter, UiDrawBatch& out, const ViewportCanvas& c,
                                  WindowSkin skin, const SkinPalette& pal, menu::ShopMode mode, i64 unit_price,
                                  u32 quantity, bool confirm_yes, u32 tick, u32 viewport_w, u32 viewport_h) {
    constexpr f32 kFontPx = 9.0f;
    constexpr f32 kQtyTextX = 220.0f;
    constexpr f32 kQtyLabelY = 131.0f;
    constexpr f32 kQtyTotalY = 145.0f;

    if (mode == menu::ShopMode::Quantity || mode == menu::ShopMode::Confirm) {
        constexpr ChromeRect kQtyRect{214.0f, 126.0f, 86.0f, 34.0f};
        presenter.DrawWindow(out, skin, c, kQtyRect, kDefaultWindowLayer + 2u);
        (void)presenter.DrawText(out, c, kQtyTextX, kQtyLabelY, kFontPx, FormatStack("Qty {}", quantity).View(),
                                 pal.accent, kDefaultTextLayer + 2u, viewport_w, viewport_h);
        (void)presenter.DrawText(out, c, kQtyTextX, kQtyTotalY, kFontPx,
                                 FormatStack("{} Z", unit_price * static_cast<i64>(quantity)).View(), pal.text,
                                 kDefaultTextLayer + 2u, viewport_w, viewport_h);
    }
    if (mode == menu::ShopMode::Confirm) {
        constexpr YesNoPromptLayout kConfirmLayout{
            .rect = {214.0f, 166.0f, 86.0f, 28.0f},
            .cursor_x = 218.0f,
            .yes_cursor_y = 170.0f,
            .no_cursor_y = 181.0f,
            .text_x = 236.0f,
            .yes_text_y = 169.0f,
            .no_text_y = 180.0f,
            .font_px = 9.0f,
            .cursor_px = 8.0f,
            .layer_offset = 3u,
        };
        DrawYesNoPrompt(presenter, out, c, skin, pal, kConfirmLayout, confirm_yes, tick, viewport_w, viewport_h);
    }
}

void RenderShopListingsWindow(const RetailUiPresenter& presenter, UiDrawBatch& out, const ViewportCanvas& c,
                              const menu::ShopController& shop, const GameContent& content, WindowSkin skin,
                              const SkinPalette& pal, u32 tick, u32 viewport_w, u32 viewport_h) {
    constexpr f32 kFontPx = 10.0f;
    constexpr f32 kCursorPx = 9.0f;
    constexpr f32 kRowStepY = 14.0f;
    constexpr f32 kListCursorX = 22.0f;
    constexpr f32 kListTextX = 42.0f;
    constexpr f32 kListPriceX = 152.0f;
    constexpr f32 kListStartY = 70.0f;
    constexpr usize kMaxVisibleListings = 8u;
    constexpr ChromeRect kListRect{20.0f, 62.0f, 188.0f, 134.0f};
    presenter.DrawWindow(out, skin, c, kListRect, kDefaultWindowLayer);

    const auto listings = shop.Listings();
    const usize row = shop.SelectedRow();
    const auto win = ScrollListWindow::Compute(listings.size(), row, kMaxVisibleListings);
    for (usize i = win.start; i < win.end; ++i) {
        const auto& entry = listings[i];
        const f32 ry = kListStartY + static_cast<f32>(i - win.start) * kRowStepY;
        const bool sel = (i == row);
        if (sel) {
            presenter.DrawHandCursor(out, c, kListCursorX, ry + 1.0f, kCursorPx, tick, kDefaultCursorLayer);
        }
        constexpr usize kShopIconCount = 16u;
        constexpr f32 kShopIconOffsetX = 10.0f;
        constexpr f32 kShopIconSizePx = 8.0f;
        (void)presenter.DrawArtSprite(out, UIArt::Icons8, entry.item_id % kShopIconCount, c,
                                      {kListTextX - kShopIconOffsetX, ry + 1.0f, kShopIconSizePx, kShopIconSizePx},
                                      {1.0f, 1.0f, 1.0f, 1.0f}, kDefaultTextLayer);
        (void)presenter.DrawText(out, c, kListTextX, ry, kFontPx, FindItemName(content, entry.item_id),
                                 sel ? pal.accent : pal.text, kDefaultTextLayer, viewport_w, viewport_h);
        const auto price_buf = FormatStack("{}Z", entry.unit_price);
        const f32 price_w = MeasureProportionalTextPx(presenter.FontMetrics(), price_buf.View(), kFontPx);
        const f32 price_x = std::max(kListPriceX - 10.0f, kListRect.x + kListRect.w - 8.0f - price_w);
        (void)presenter.DrawText(out, c, price_x, ry, kFontPx, price_buf.View(), pal.text, kDefaultTextLayer,
                                 viewport_w, viewport_h);
    }
}

void RenderShopEquipPromptAndFooter(const RetailUiPresenter& presenter, UiDrawBatch& out, const ViewportCanvas& c,
                                    WindowSkin skin, const SkinPalette& pal, const menu::ShopController& shop, u32 tick,
                                    u32 viewport_w, u32 viewport_h) {
    constexpr f32 kFontPx = 10.0f;
    constexpr ChromeRect kStatusRect{20.0f, 204.0f, 280.0f, 18.0f};
    constexpr f32 kStatusTextX = 28.0f;
    constexpr f32 kStatusTextY = 208.0f;
    if (shop.IsEquipPromptOpen()) {
        constexpr YesNoPromptLayout kEquipPromptLayout{
            .rect = {214.0f, 128.0f, 86.0f, 44.0f},
            .title = "Equip now?",
            .title_x = 220.0f,
            .title_y = 132.0f,
            .cursor_x = 218.0f,
            .yes_cursor_y = 145.0f,
            .no_cursor_y = 157.0f,
            .text_x = 236.0f,
            .yes_text_y = 144.0f,
            .no_text_y = 156.0f,
            .font_px = 8.0f,
            .cursor_px = 8.0f,
            .layer_offset = 4u,
        };
        DrawYesNoPrompt(presenter, out, c, skin, pal, kEquipPromptLayout, shop.EquipPromptYes(), tick, viewport_w,
                        viewport_h);
    }
    if (!shop.StatusText().empty()) {
        presenter.DrawWindow(out, skin, c, kStatusRect, kDefaultWindowLayer + 1u);
        (void)presenter.DrawText(out, c, kStatusTextX, kStatusTextY, kFontPx, shop.StatusText(), pal.accent,
                                 kDefaultTextLayer + 1u, viewport_w, viewport_h);
    } else if (shop.Mode() == menu::ShopMode::Quantity && !shop.IsEquipPromptOpen()) {
        const auto hints = std::to_array<RetailUiPresenter::FooterHint>({
            {"[L1/R1]", "+/-10"},
            {"[X]", "Confirm"},
            {"[O]", "Back"},
        });
        presenter.DrawFooterHints(out, skin, c, hints, kDefaultWindowLayer + 1u, viewport_w, viewport_h);
    } else {
        const auto hints = std::to_array<RetailUiPresenter::FooterHint>({
            {"[X]", "Confirm"},
            {"[O]", "Back"},
        });
        presenter.DrawFooterHints(out, skin, c, hints, kDefaultWindowLayer + 1u, viewport_w, viewport_h);
    }
}

} // namespace

void RenderInn(const menu::InnController& inn, const RetailUiPresenter& presenter, UiDrawBatch& out,
               const party::PartyRoster& roster, const party::Inventory& inventory, WindowSkin skin, u32 tick,
               u32 viewport_w, u32 viewport_h) {
    if (!ShouldRenderNativeUiScreen(kUiScreenBitShop)) return;
    if (!inn.IsOpen()) return;

    constexpr f32 kFontPx = 10.0f;
    constexpr f32 kPageCursorPx = 10.0f;
    constexpr f32 kBodyTextX = 28.0f;
    constexpr f32 kPromptTextY = 176.0f;
    constexpr f32 kRestingTextY = 184.0f;
    constexpr f32 kResultTextY = 180.0f;
    constexpr f32 kPageCursorX = 284.0f;
    constexpr f32 kPageCursorY = 210.0f;
    const ViewportCanvas c = RetailUiPresenter::MakeCanvas(viewport_w, viewport_h);
    const SkinPalette pal = LookupSkinPalette(skin);

    presenter.DrawHeaderBar(out, skin, c, "Inn", kDefaultWindowLayer, viewport_w, viewport_h);
    DrawZennyBadge(presenter, out, c, skin, pal, inventory.currency, viewport_w, viewport_h);

    constexpr ChromeRect kBodyRect{20.0f, 168.0f, 280.0f, 56.0f};
    presenter.DrawWindow(out, skin, c, kBodyRect, kDefaultWindowLayer);

    if (inn.Mode() == menu::InnMode::Prompt) {
        const u32 cost = menu::InnController::CalculateCost(inn.Offer(), roster);
        (void)presenter.DrawText(out, c, kBodyTextX, kPromptTextY, kFontPx,
                                 FormatStack("Rest at the Inn for {} Z?", cost).View(), pal.text, kDefaultTextLayer,
                                 viewport_w, viewport_h);
        constexpr YesNoPromptLayout kInnPromptLayout{
            .rect = {204.0f, 122.0f, 96.0f, 40.0f},
            .cursor_x = 208.0f,
            .yes_cursor_y = 129.0f,
            .no_cursor_y = 143.0f,
            .text_x = 228.0f,
            .yes_text_y = 128.0f,
            .no_text_y = 142.0f,
            .font_px = 10.0f,
            .cursor_px = 9.0f,
            .layer_offset = 2u,
        };
        DrawYesNoPrompt(presenter, out, c, skin, pal, kInnPromptLayout, inn.SelectedYes(), tick, viewport_w,
                        viewport_h);
    } else if (inn.Mode() == menu::InnMode::Resting) {
        (void)presenter.DrawText(out, c, kBodyTextX, kRestingTextY, kFontPx, "Resting...", pal.accent,
                                 kDefaultTextLayer, viewport_w, viewport_h);
    } else if (inn.Mode() == menu::InnMode::Result) {
        const StrView msg = inn.StatusText().empty() ? StrView{"HP and AP fully restored!"} : StrView{inn.StatusText()};
        (void)presenter.DrawText(out, c, kBodyTextX, kResultTextY, kFontPx, msg, pal.text, kDefaultTextLayer,
                                 viewport_w, viewport_h);
        presenter.DrawPageCursor(out, c, kPageCursorX, kPageCursorY, kPageCursorPx, tick, kDefaultCursorLayer);
    }
}

void RenderShop(const menu::ShopController& shop, const RetailUiPresenter& presenter, UiDrawBatch& out,
                const GameContent& content, const party::Inventory& inventory, WindowSkin skin, u32 tick,
                u32 viewport_w, u32 viewport_h, const party::PartyRoster* roster) {
    if (!ShouldRenderNativeUiScreen(kUiScreenBitShop)) return;
    if (!shop.IsOpen()) return;

    constexpr f32 kFontPx = 10.0f;
    constexpr f32 kCursorPx = 9.0f;
    constexpr f32 kRowStepY = 14.0f;
    constexpr f32 kListCursorX = 22.0f;
    constexpr f32 kListTextX = 42.0f;
    constexpr f32 kRootStartY = 72.0f;
    const ViewportCanvas c = RetailUiPresenter::MakeCanvas(viewport_w, viewport_h);
    const SkinPalette pal = LookupSkinPalette(skin);

    const StrView trade_title = shop.IsBuying() ? StrView{"Buy"} : StrView{"Sell"};
    const StrView header_title = shop.Mode() == menu::ShopMode::Root ? StrView{"Welcome!"} : trade_title;
    presenter.DrawHeaderBar(out, skin, c, header_title, kDefaultWindowLayer, viewport_w, viewport_h);
    DrawZennyBadge(presenter, out, c, skin, pal, inventory.currency, viewport_w, viewport_h);

    if (shop.Mode() == menu::ShopMode::Root) {
        constexpr ChromeRect kRootRect{20.0f, 64.0f, 110.0f, 58.0f};
        constexpr std::array<StrView, kRootMenuRows> kRootLabels{"Buy", "Sell", "Leave"};
        presenter.DrawWindow(out, skin, c, kRootRect, kDefaultWindowLayer);
        for (usize i = 0u; i < kRootMenuRows; ++i) {
            const f32 ry = kRootStartY + static_cast<f32>(i) * kRowStepY;
            const bool sel = (i == shop.RootRow());
            if (sel) presenter.DrawHandCursor(out, c, kListCursorX, ry + 1.0f, kCursorPx, tick, kDefaultCursorLayer);
            (void)presenter.DrawText(out, c, kListTextX, ry, kFontPx, kRootLabels[i], sel ? pal.accent : pal.text,
                                     kDefaultTextLayer, viewport_w, viewport_h);
        }
        return;
    }

    RenderShopListingsWindow(presenter, out, c, shop, content, skin, pal, tick, viewport_w, viewport_h);

    const auto listings = shop.Listings();
    const usize row = shop.SelectedRow();
    const i64 unit_price = row < listings.size() ? listings[row].unit_price : 0;
    if (shop.Mode() == menu::ShopMode::Buy && row < listings.size() && roster != nullptr) {
        if (const Item* sel_item = FindItemById(content, listings[row].item_id);
            sel_item != nullptr && sel_item->category != 0u) {
            RenderShopEquipPreview(presenter, out, c, skin, pal, content, *sel_item, *roster, inventory, viewport_w,
                                   viewport_h, tick);
        }
    }
    RenderShopQuantityAndConfirm(presenter, out, c, skin, pal, shop.Mode(), unit_price, shop.Quantity(),
                                 shop.ConfirmYes(), tick, viewport_w, viewport_h);
    RenderShopEquipPromptAndFooter(presenter, out, c, skin, pal, shop, tick, viewport_w, viewport_h);
}

} // namespace bof3::ui
