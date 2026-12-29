#include <bof3/assets/schema/content.hpp>
#include <bof3/render/ui/retail_ui_presenter.hpp>
#include <bof3/render/ui/widgets_render.hpp>
#include <bof3/systems/battle/command_ring.hpp>
#include <bof3/systems/core/types.hpp>
#include <bof3/systems/field/camp_menu.hpp>
#include <bof3/systems/field/dialogue_box.hpp>
#include <bof3/systems/field/inn_controller.hpp>
#include <bof3/systems/field/shop_controller.hpp>
#include <bof3/systems/party/inventory.hpp>
#include <bof3/systems/party/party.hpp>

#include "widgets_internal.hpp"

#include <algorithm>
#include <array>
#include <cmath>

namespace bof3::ui {
namespace {

using namespace ::core;

constexpr f32 kQuarterTurnRad = math::kPi * 0.5f;
constexpr f32 kSelectedScale = 1.18f;
constexpr f32 kSelectedBobPx = 2.0f;
constexpr f32 kUnselectedAlpha = 0.72f;
constexpr usize kObserveCellIndex = 7u;
constexpr usize kTacticalCellStart = 8u;
constexpr usize kRootMenuRows = 3u;
constexpr sdk::ColorRGBA kBattleApLineColor{0.42f, 0.18f, 0.88f, 1.0f};

[[nodiscard]] Viseme MapUiViseme(dialogue::SpeechViseme v) noexcept {
    switch (v) {
    case dialogue::SpeechViseme::Open:
        return Viseme::OpenA;
    case dialogue::SpeechViseme::Wide:
        return Viseme::MidE;
    case dialogue::SpeechViseme::Round:
        return Viseme::RoundU;
    case dialogue::SpeechViseme::Closed:
        return Viseme::ClosedM;
    case dialogue::SpeechViseme::Silence:
        return Viseme::Silence;
    }
    return Viseme::Silence;
}

void RenderBattlePopups(const RetailUiPresenter& presenter, UiDrawBatch& out, const ViewportCanvas& c,
                        const battle::BattleHudView& hud, u32 viewport_w, u32 viewport_h) {
    constexpr f32 kPopupFontPx = 11.0f;
    constexpr u32 kPopupLayerOffset = 3u;
    constexpr sdk::ColorRGBA kHealColor{0.36f, 0.96f, 0.48f, 1.0f};
    constexpr sdk::ColorRGBA kCritColor{1.0f, 0.88f, 0.28f, 1.0f};
    constexpr sdk::ColorRGBA kDmgColor{1.0f, 1.0f, 1.0f, 1.0f};
    constexpr usize kPopupTextCap = 32u;
    for (const auto& pop : hud.popups) {
        StackText<kPopupTextCap> text_buf{};
        StrView text = "MISS";
        sdk::ColorRGBA col = kDmgColor;
        if (!pop.miss) {
            if (pop.heal) {
                text_buf = FormatStack<kPopupTextCap>("+{}", pop.amount);
                col = kHealColor;
            } else {
                text_buf = FormatStack<kPopupTextCap>("{}", pop.amount);
                if (pop.critical) col = kCritColor;
            }
            text = text_buf.View();
        }
        (void)presenter.DrawText(out, c, pop.logical_x, pop.logical_y, kPopupFontPx, text, col,
                                 kDefaultCursorLayer + kPopupLayerOffset, viewport_w, viewport_h);
    }
}

void RenderDialogueChoices(const RetailUiPresenter& presenter, UiDrawBatch& out, WindowSkin skin,
                           const ViewportCanvas& c, const SkinPalette& pal, Span<const Str> choices,
                           usize choice_cursor, f32 box_y, u32 tick, u32 viewport_w, u32 viewport_h) {
    constexpr f32 kChoiceX = 184.0f;
    constexpr f32 kChoiceW = 116.0f;
    constexpr f32 kChoicePadY = 6.0f;
    constexpr f32 kChoiceRowH = 14.0f;
    constexpr f32 kChoiceGapAboveBox = 6.0f;
    constexpr f32 kChoiceCursorX = 188.0f;
    constexpr f32 kChoiceTextX = 208.0f;
    constexpr f32 kChoiceCursorPx = 10.0f;
    constexpr f32 kFontPx = 11.0f;
    constexpr u32 kChoiceWindowLayerOffset = 3u;
    constexpr u32 kChoiceContentLayerOffset = 4u;

    const f32 choice_h = kChoicePadY * 2.0f + static_cast<f32>(choices.size()) * kChoiceRowH;
    const f32 choice_y = box_y - kChoiceGapAboveBox - choice_h;
    presenter.DrawWindow(out, skin, c, {kChoiceX, choice_y, kChoiceW, choice_h},
                         kDefaultWindowLayer + kChoiceWindowLayerOffset);
    for (usize i = 0u; i < choices.size(); ++i) {
        const f32 ry = choice_y + kChoicePadY + static_cast<f32>(i) * kChoiceRowH;
        const bool sel = (i == choice_cursor);
        if (sel) {
            presenter.DrawHandCursor(out, c, kChoiceCursorX, ry + 1.0f, kChoiceCursorPx, tick,
                                     kDefaultCursorLayer + kChoiceContentLayerOffset);
        }
        (void)presenter.DrawText(out, c, kChoiceTextX, ry, kFontPx, choices[i], sel ? pal.accent : pal.text,
                                 kDefaultTextLayer + kChoiceContentLayerOffset, viewport_w, viewport_h);
    }
}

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
    constexpr f32 kCursorPx = 8.0f;
    constexpr f32 kQtyTextX = 220.0f;
    constexpr f32 kQtyLabelY = 131.0f;
    constexpr f32 kQtyTotalY = 145.0f;
    constexpr f32 kConfirmCursorX = 218.0f;
    constexpr f32 kConfirmYesCursorY = 170.0f;
    constexpr f32 kConfirmNoCursorY = 181.0f;
    constexpr f32 kConfirmTextX = 236.0f;
    constexpr f32 kConfirmYesTextY = 169.0f;
    constexpr f32 kConfirmNoTextY = 180.0f;
    constexpr u32 kConfirmLayerOffset = 3u;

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
        constexpr ChromeRect kConfirmRect{214.0f, 166.0f, 86.0f, 28.0f};
        presenter.DrawWindow(out, skin, c, kConfirmRect, kDefaultWindowLayer + kConfirmLayerOffset);
        presenter.DrawHandCursor(out, c, kConfirmCursorX, confirm_yes ? kConfirmYesCursorY : kConfirmNoCursorY,
                                 kCursorPx, tick, kDefaultCursorLayer + kConfirmLayerOffset);
        (void)presenter.DrawText(out, c, kConfirmTextX, kConfirmYesTextY, kFontPx, "Yes",
                                 confirm_yes ? pal.accent : pal.text, kDefaultTextLayer + kConfirmLayerOffset,
                                 viewport_w, viewport_h);
        (void)presenter.DrawText(out, c, kConfirmTextX, kConfirmNoTextY, kFontPx, "No",
                                 !confirm_yes ? pal.accent : pal.text, kDefaultTextLayer + kConfirmLayerOffset,
                                 viewport_w, viewport_h);
    }
}

} // namespace

void RenderCommandRing(const battle::CommandRing& ring, const RetailUiPresenter& presenter, UiDrawBatch& out,
                       f32 center_lx, f32 center_ly, WindowSkin skin, u32 tick, u32 viewport_w, u32 viewport_h) {
    constexpr f32 kRingRadiusPx = 28.0f;
    constexpr f32 kBaseIconPx = 24.0f;
    constexpr f32 kTargetCursorOffsetX = 24.0f;
    constexpr f32 kTargetCursorOffsetY = 6.0f;
    constexpr f32 kTargetCursorPx = 12.0f;
    constexpr f32 kPillW = 64.0f;
    constexpr f32 kPillH = 16.0f;
    constexpr f32 kPillGapY = 16.0f;
    constexpr f32 kPillPadX = 10.0f;
    constexpr f32 kPillPadY = 3.0f;
    constexpr f32 kFontPx = 9.0f;

    const ViewportCanvas c = RetailUiPresenter::MakeCanvas(viewport_w, viewport_h);
    const SkinPalette pal = LookupSkinPalette(skin);

    if (ring.Layer() == battle::RingLayer::TargetSelect) {
        presenter.DrawHandCursor(out, c, center_lx - kTargetCursorOffsetX, center_ly - kTargetCursorOffsetY,
                                 kTargetCursorPx, tick, kDefaultCursorLayer);
        return;
    }

    const bool tactical = (ring.Layer() == battle::RingLayer::Tactical);
    const usize count = tactical ? battle::kTacticalRingSlotCount : battle::kPrimaryRingSlotCount;
    const usize active_idx =
        tactical ? static_cast<usize>(ring.TacticalSlot()) : static_cast<usize>(ring.PrimarySlot());
    const f32 step_rad = math::kTwoPi / static_cast<f32>(count);
    const f32 bob = std::sin(ring.PulsePhase()) * kSelectedBobPx;

    for (usize i = 0u; i < count; ++i) {
        const bool selected = (i == active_idx);
        const f32 angle = (static_cast<f32>(i) * step_rad) - ring.CurrentAngleRad() - kQuarterTurnRad;
        const f32 scale = selected ? kSelectedScale : 1.0f;
        const f32 sz = kBaseIconPx * scale;
        const f32 px = center_lx + std::cos(angle) * kRingRadiusPx - sz * 0.5f;
        const f32 py = center_ly + std::sin(angle) * kRingRadiusPx + (selected ? -bob : 0.0f) - sz * 0.5f;

        usize icon_idx = i;
        if (tactical) {
            icon_idx = kTacticalCellStart + i;
        } else if (i == static_cast<usize>(battle::PrimaryRingSlot::DefendOrObserve) && ring.ObserveMode()) {
            icon_idx = kObserveCellIndex;
        }
        const sdk::ColorRGBA tint =
            selected ? sdk::ColorRGBA{1.0f, 1.0f, 1.0f, 1.0f}
                     : sdk::ColorRGBA{kUnselectedAlpha, kUnselectedAlpha, kUnselectedAlpha, kUnselectedAlpha};
        const u32 layer = selected ? (kDefaultCursorLayer + 1u) : kDefaultCursorLayer;
        (void)presenter.DrawCommandIcon(out, icon_idx, c, {px, py, sz, sz}, tint, layer);
    }

    const f32 pill_x = center_lx - kPillW * 0.5f;
    const f32 pill_y = center_ly + kRingRadiusPx + kPillGapY;
    presenter.DrawWindow(out, skin, c, {pill_x, pill_y, kPillW, kPillH}, kDefaultWindowLayer);
    const StrView active_label = ring.ActiveLabel();
    const f32 label_w = MeasureProportionalTextPx(presenter.FontMetrics(), active_label, kFontPx);
    const f32 label_x = pill_x + std::max(kPillPadX * 0.4f, (kPillW - label_w) * 0.5f);
    const f32 label_y = pill_y + std::max(kPillPadY * 0.5f, (kPillH - kFontPx) * 0.5f);
    (void)presenter.DrawText(out, c, label_x, label_y, kFontPx, active_label, pal.accent, kDefaultTextLayer, viewport_w,
                             viewport_h);
}

void RenderBattleSubmenuWindow(const RetailUiPresenter& presenter, UiDrawBatch& out, const ViewportCanvas& c,
                               const battle::BattleHudView& hud, WindowSkin skin, const SkinPalette& pal, u32 tick,
                               u32 viewport_w, u32 viewport_h) {
    if (!hud.submenu.open) return;
    constexpr f32 kSmallFontPx = 7.5f;
    constexpr f32 kEntryFontPx = 9.0f;
    constexpr f32 kSubmenuX = 20.0f;
    constexpr f32 kSubmenuMinY = 42.0f;
    constexpr f32 kSubmenuW = 148.0f;
    constexpr f32 kSubmenuBaseH = 20.0f;
    constexpr f32 kSubmenuTitlePadX = 8.0f;
    constexpr f32 kSubmenuTitlePadY = 4.0f;
    constexpr f32 kSubmenuRowStartY = 16.0f;
    constexpr f32 kSubmenuRowH = 14.0f;
    constexpr f32 kSubmenuTextOffsetX = 22.0f;
    constexpr usize kMaxSubmenuRows = 6u;
    constexpr usize kCardsPerRow = 3u;
    constexpr f32 kCardY = 202.0f;
    constexpr f32 kCardRowStep = 26.0f;
    constexpr sdk::ColorRGBA kDisabledSpellColor{0.58f, 0.58f, 0.64f, 0.78f};

    const usize card_rows = std::max<usize>(1u, (hud.party.size() + kCardsPerRow - 1u) / kCardsPerRow);
    const f32 top_card_y = kCardY - static_cast<f32>(card_rows - 1u) * kCardRowStep;
    const f32 max_bottom_y = top_card_y - 6.0f;
    const f32 max_h = std::max(kSubmenuBaseH + kSubmenuRowH, max_bottom_y - kSubmenuMinY);
    const auto fit_rows = static_cast<usize>(std::max(1.0f, (max_h - kSubmenuBaseH) / kSubmenuRowH));
    const usize visible_cap = std::min(kMaxSubmenuRows, fit_rows);
    const usize visible = std::min(hud.submenu.entries.size(), visible_cap);
    const f32 h = kSubmenuBaseH + static_cast<f32>(std::max<usize>(1u, visible)) * kSubmenuRowH;
    const f32 submenu_y = std::max(kSubmenuMinY, max_bottom_y - h);
    presenter.DrawWindow(out, skin, c, {kSubmenuX, submenu_y, kSubmenuW, h}, kDefaultWindowLayer + 2u);
    if (!hud.submenu.title.empty()) {
        (void)presenter.DrawText(out, c, kSubmenuX + kSubmenuTitlePadX, submenu_y + kSubmenuTitlePadY, kSmallFontPx,
                                 hud.submenu.title, pal.accent, kDefaultTextLayer + 2u, viewport_w, viewport_h);
    }
    const usize scroll =
        hud.submenu.selected_index >= visible_cap ? (hud.submenu.selected_index - visible_cap + 1u) : 0u;
    const usize end = std::min(hud.submenu.entries.size(), scroll + visible_cap);
    for (usize i = scroll; i < end; ++i) {
        const f32 ry = submenu_y + kSubmenuRowStartY + static_cast<f32>(i - scroll) * kSubmenuRowH;
        const bool sel = (i == hud.submenu.selected_index);
        const StrView entry = hud.submenu.entries[i];
        const bool unaffordable = entry.find("[Low AP]") != StrView::npos;
        if (sel) {
            presenter.DrawHandCursor(out, c, kSubmenuX + 2.0f, ry + 1.0f, kEntryFontPx, tick, kDefaultCursorLayer + 2u);
        }
        sdk::ColorRGBA col = pal.text;
        if (unaffordable) {
            col = kDisabledSpellColor;
        } else if (sel) {
            col = pal.accent;
        }
        (void)presenter.DrawText(out, c, kSubmenuX + kSubmenuTextOffsetX, ry, kEntryFontPx, entry, col,
                                 kDefaultTextLayer + 2u, viewport_w, viewport_h);
    }
}

void RenderBattleHud(const RetailUiPresenter& presenter, UiDrawBatch& out, const battle::BattleHudView& hud,
                     WindowSkin skin, u32 tick, u32 viewport_w, u32 viewport_h) {
    constexpr f32 kCardY = 202.0f;
    constexpr f32 kCardW = 92.0f;
    constexpr f32 kCardH = 24.0f;
    constexpr f32 kCardGap = 4.0f;
    constexpr f32 kCardStartX = 18.0f;
    constexpr f32 kCardPadX = 5.0f;
    constexpr f32 kCardNameOffsetY = 3.0f;
    constexpr f32 kCardStatOffsetX = 50.0f;
    constexpr f32 kCardApOffsetY = 3.0f;
    constexpr f32 kCardHpOffsetY = 13.0f;
    constexpr f32 kCardHpBarOffsetY = 15.0f;
    constexpr f32 kCardApLineOffsetY = 19.0f;
    constexpr f32 kCardGaugeW = 42.0f;
    constexpr f32 kCardHpBarH = 3.0f;
    constexpr f32 kCardApLineH = 1.5f;
    constexpr f32 kSmallFontPx = 7.5f;

    const ViewportCanvas c = RetailUiPresenter::MakeCanvas(viewport_w, viewport_h);
    const SkinPalette pal = LookupSkinPalette(skin);

    if (!hud.banner.empty()) {
        presenter.DrawHeaderBar(out, skin, c, hud.banner, kDefaultWindowLayer, viewport_w, viewport_h);
    }

    constexpr usize kCardsPerRow = 3u;
    constexpr f32 kCardRowStep = kCardH + 2.0f;
    const usize count = hud.party.size();
    for (usize i = 0u; i < count; ++i) {
        const auto& card = hud.party[i];
        const usize row = i / kCardsPerRow;
        const usize col = i % kCardsPerRow;
        const f32 cx = kCardStartX + static_cast<f32>(col) * (kCardW + kCardGap);
        const f32 cy = kCardY - static_cast<f32>(row) * kCardRowStep;
        presenter.DrawWindow(out, skin, c, {cx, cy, kCardW, kCardH}, kDefaultWindowLayer);

        const bool ko = (card.hp <= 0);
        const sdk::ColorRGBA active_col = card.active_turn ? pal.accent : pal.text;
        const sdk::ColorRGBA name_col = ko ? kCriticalStatColor : active_col;
        (void)presenter.DrawText(out, c, cx + kCardPadX, cy + kCardNameOffsetY, kSmallFontPx, card.name, name_col,
                                 kDefaultTextLayer, viewport_w, viewport_h);
        if (!card.status_tag.empty()) {
            constexpr f32 kCardStatusOffsetX = 32.0f;
            const f32 name_end_x =
                kCardPadX + MeasureProportionalTextPx(presenter.FontMetrics(), card.name, kSmallFontPx) + 2.0f;
            const f32 status_x = cx + std::max(kCardStatusOffsetX, name_end_x);
            (void)presenter.DrawText(out, c, status_x, cy + kCardNameOffsetY, kSmallFontPx, card.status_tag,
                                     kLowStatColor, kDefaultTextLayer, viewport_w, viewport_h);
        }

        const f32 hp_ratio = card.max_hp > 0 ? static_cast<f32>(card.hp) / static_cast<f32>(card.max_hp) : 0.0f;
        const f32 ap_ratio =
            card.max_ap > 0 ? std::clamp(static_cast<f32>(card.ap) / static_cast<f32>(card.max_ap), 0.0f, 1.0f) : 0.0f;
        RetailUiPresenter::DrawGauge(out, c, {cx + kCardPadX, cy + kCardHpBarOffsetY, kCardGaugeW, kCardHpBarH},
                                     hp_ratio, kBattleHpColor, kDefaultGaugeLayer);
        if (ap_ratio > 0.0f) {
            out.PushQuad(
                {c.X(cx + kCardPadX), c.Y(cy + kCardApLineOffsetY), c.W(kCardGaugeW * ap_ratio), c.H(kCardApLineH)},
                kBattleApLineColor, kDefaultGaugeLayer + 1u);
        }

        const f32 sx = cx + kCardStatOffsetX;
        (void)presenter.DrawText(out, c, sx, cy + kCardApOffsetY, kSmallFontPx, FormatStack("AP {}", card.ap).View(),
                                 ResolveApColor(card.ap, card.max_ap, ko, pal.text), kDefaultTextLayer, viewport_w,
                                 viewport_h);
        (void)presenter.DrawText(out, c, sx, cy + kCardHpOffsetY, kSmallFontPx, FormatStack("HP {}", card.hp).View(),
                                 ResolveHpColor(card.hp, card.max_hp, pal.text), kDefaultTextLayer, viewport_w,
                                 viewport_h);
    }

    RenderBattleSubmenuWindow(presenter, out, c, hud, skin, pal, tick, viewport_w, viewport_h);
    RenderBattlePopups(presenter, out, c, hud, viewport_w, viewport_h);
}

void RenderDialogueBox(const dialogue::DialogueBox& box, const RetailUiPresenter& presenter, UiDrawBatch& out,
                       WindowSkin skin, u32 tick, u32 viewport_w, u32 viewport_h) {
    if (!box.Active()) return;

    constexpr ChromeRect kBoxRect{20.0f, 168.0f, 280.0f, 56.0f};
    constexpr f32 kPortraitX = 24.0f;
    constexpr f32 kPortraitY = 172.0f;
    constexpr f32 kPortraitH = 48.0f;
    constexpr f32 kTextLeftNoPortrait = 28.0f;
    constexpr f32 kTextLeftWithPortrait = 70.0f;
    constexpr f32 kSpeakerY = 171.0f;
    constexpr f32 kBodyWithSpeakerY = 183.0f;
    constexpr f32 kBodyNoSpeakerY = 174.0f;
    constexpr f32 kLineStepY = 12.0f;
    constexpr f32 kFontPx = 11.0f;
    constexpr f32 kPageCursorX = 284.0f;
    constexpr f32 kPageCursorY = 210.0f;
    constexpr f32 kPageCursorPx = 10.0f;
    constexpr u32 kBlinkPeriodTicks = 180u;
    constexpr u32 kBlinkStartTick = 174u;
    constexpr u32 kMaxVisibleLines = 3u;

    const ViewportCanvas c = RetailUiPresenter::MakeCanvas(viewport_w, viewport_h);
    const SkinPalette pal = LookupSkinPalette(skin);
    presenter.DrawWindow(out, skin, c, kBoxRect, kDefaultWindowLayer);

    bool has_portrait = false;
    if (box.PortraitId() >= 0) {
        const auto actor = static_cast<PortraitActor>(static_cast<u32>(box.PortraitId()) % kPortraitActorCount);
        const PortraitExpressionState expr{
            .actor = actor,
            .mood = static_cast<FacialMood>(static_cast<u8>(box.CurrentMood())),
            .viseme = box.State() == dialogue::BoxState::Typing ? MapUiViseme(box.LastViseme()) : Viseme::Silence,
            .blinking = (tick % kBlinkPeriodTicks) >= kBlinkStartTick,
            .flip_horizontal = false,
        };
        has_portrait =
            presenter.DrawPortrait(out, c, expr, kPortraitX, kPortraitY, kPortraitH, tick, kDefaultWindowLayer + 2u);
    }

    const f32 text_x = has_portrait ? kTextLeftWithPortrait : kTextLeftNoPortrait;
    f32 line_y = kBodyNoSpeakerY;
    if (!box.Speaker().empty()) {
        (void)presenter.DrawText(out, c, text_x, kSpeakerY, kFontPx, box.Speaker(), pal.accent, kDefaultTextLayer,
                                 viewport_w, viewport_h);
        line_y = kBodyWithSpeakerY;
    }

    const Str visible = box.VisiblePageText();
    usize pos = 0u;
    u32 line_idx = 0u;
    while (pos < visible.size() && line_idx < kMaxVisibleLines) {
        const usize nl = visible.find('\n', pos);
        const StrView seg = nl == Str::npos ? StrView{visible}.substr(pos) : StrView{visible}.substr(pos, nl - pos);
        if (!seg.empty()) {
            (void)presenter.DrawText(out, c, text_x, line_y + static_cast<f32>(line_idx) * kLineStepY, kFontPx, seg,
                                     pal.text, kDefaultTextLayer, viewport_w, viewport_h);
        }
        ++line_idx;
        if (nl == Str::npos) break;
        pos = nl + 1u;
    }

    if (box.State() == dialogue::BoxState::WaitPage) {
        presenter.DrawPageCursor(out, c, kPageCursorX, kPageCursorY, kPageCursorPx, tick, kDefaultCursorLayer);
    }
    if (box.State() == dialogue::BoxState::Choosing && !box.Choices().empty()) {
        RenderDialogueChoices(presenter, out, skin, c, pal, box.Choices(), box.SelectedChoice(), kBoxRect.y, tick,
                              viewport_w, viewport_h);
    }
}

void RenderInn(const menu::InnController& inn, const RetailUiPresenter& presenter, UiDrawBatch& out,
               const party::PartyRoster& roster, const party::Inventory& inventory, WindowSkin skin, u32 tick,
               u32 viewport_w, u32 viewport_h) {
    if (!inn.IsOpen()) return;

    constexpr f32 kFontPx = 10.0f;
    constexpr f32 kCursorPx = 9.0f;
    constexpr f32 kPageCursorPx = 10.0f;
    constexpr f32 kZennyTextPadX = 6.0f;
    constexpr f32 kZennyTextPadY = 3.0f;
    constexpr f32 kBodyTextX = 28.0f;
    constexpr f32 kPromptTextY = 176.0f;
    constexpr f32 kRestingTextY = 184.0f;
    constexpr f32 kResultTextY = 180.0f;
    constexpr f32 kChoiceCursorX = 208.0f;
    constexpr f32 kChoiceYesCursorY = 129.0f;
    constexpr f32 kChoiceNoCursorY = 143.0f;
    constexpr f32 kChoiceTextX = 228.0f;
    constexpr f32 kChoiceYesTextY = 128.0f;
    constexpr f32 kChoiceNoTextY = 142.0f;
    constexpr f32 kPageCursorX = 284.0f;
    constexpr f32 kPageCursorY = 210.0f;
    const ViewportCanvas c = RetailUiPresenter::MakeCanvas(viewport_w, viewport_h);
    const SkinPalette pal = LookupSkinPalette(skin);

    presenter.DrawHeaderBar(out, skin, c, "Inn", kDefaultWindowLayer, viewport_w, viewport_h);
    presenter.DrawWindow(out, skin, c,
                         {kRetailZennyWindowX, kRetailZennyWindowY, kRetailZennyWindowW, kRetailZennyWindowH},
                         kDefaultWindowLayer);
    (void)presenter.DrawText(out, c, kRetailZennyWindowX + kZennyTextPadX, kRetailZennyWindowY + kZennyTextPadY,
                             kFontPx, FormatStack("{} Z", inventory.currency).View(), pal.accent, kDefaultTextLayer,
                             viewport_w, viewport_h);

    constexpr ChromeRect kBodyRect{20.0f, 168.0f, 280.0f, 56.0f};
    presenter.DrawWindow(out, skin, c, kBodyRect, kDefaultWindowLayer);

    if (inn.Mode() == menu::InnMode::Prompt) {
        const u32 cost = menu::InnController::CalculateCost(inn.Offer(), roster);
        (void)presenter.DrawText(out, c, kBodyTextX, kPromptTextY, kFontPx,
                                 FormatStack("Rest at the Inn for {} Z?", cost).View(), pal.text, kDefaultTextLayer,
                                 viewport_w, viewport_h);

        constexpr ChromeRect kChoiceRect{204.0f, 122.0f, 96.0f, 40.0f};
        presenter.DrawWindow(out, skin, c, kChoiceRect, kDefaultWindowLayer + 2u);
        presenter.DrawHandCursor(out, c, kChoiceCursorX, inn.SelectedYes() ? kChoiceYesCursorY : kChoiceNoCursorY,
                                 kCursorPx, tick, kDefaultCursorLayer + 2u);
        (void)presenter.DrawText(out, c, kChoiceTextX, kChoiceYesTextY, kFontPx, "Yes",
                                 inn.SelectedYes() ? pal.accent : pal.text, kDefaultTextLayer + 2u, viewport_w,
                                 viewport_h);
        (void)presenter.DrawText(out, c, kChoiceTextX, kChoiceNoTextY, kFontPx, "No",
                                 !inn.SelectedYes() ? pal.accent : pal.text, kDefaultTextLayer + 2u, viewport_w,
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
    const usize scroll = row >= kMaxVisibleListings ? (row - kMaxVisibleListings + 1u) : 0u;
    const usize end = std::min(listings.size(), scroll + kMaxVisibleListings);
    for (usize i = scroll; i < end; ++i) {
        const auto& entry = listings[i];
        const f32 ry = kListStartY + static_cast<f32>(i - scroll) * kRowStepY;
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

namespace {

void RenderShopEquipPromptAndFooter(const RetailUiPresenter& presenter, UiDrawBatch& out, const ViewportCanvas& c,
                                    WindowSkin skin, const SkinPalette& pal, const menu::ShopController& shop, u32 tick,
                                    u32 viewport_w, u32 viewport_h) {
    constexpr f32 kFontPx = 10.0f;
    constexpr ChromeRect kStatusRect{20.0f, 204.0f, 280.0f, 18.0f};
    constexpr f32 kStatusTextX = 28.0f;
    constexpr f32 kStatusTextY = 208.0f;
    if (shop.IsEquipPromptOpen()) {
        constexpr ChromeRect kEquipPromptRect{214.0f, 128.0f, 86.0f, 44.0f};
        constexpr u32 kPromptLayerOffset = 4u;
        constexpr f32 kPromptFontPx = 8.0f;
        constexpr f32 kPromptTitleX = 220.0f;
        constexpr f32 kPromptTitleY = 132.0f;
        constexpr f32 kPromptCursorX = 218.0f;
        constexpr f32 kPromptYesCursorY = 145.0f;
        constexpr f32 kPromptNoCursorY = 157.0f;
        constexpr f32 kPromptTextX = 236.0f;
        constexpr f32 kPromptYesTextY = 144.0f;
        constexpr f32 kPromptNoTextY = 156.0f;
        presenter.DrawWindow(out, skin, c, kEquipPromptRect, kDefaultWindowLayer + kPromptLayerOffset);
        (void)presenter.DrawText(out, c, kPromptTitleX, kPromptTitleY, kPromptFontPx, "Equip now?", pal.accent,
                                 kDefaultTextLayer + kPromptLayerOffset, viewport_w, viewport_h);
        const bool yes = shop.EquipPromptYes();
        presenter.DrawHandCursor(out, c, kPromptCursorX, yes ? kPromptYesCursorY : kPromptNoCursorY, kPromptFontPx,
                                 tick, kDefaultCursorLayer + kPromptLayerOffset);
        (void)presenter.DrawText(out, c, kPromptTextX, kPromptYesTextY, kPromptFontPx, "Yes",
                                 yes ? pal.accent : pal.text, kDefaultTextLayer + kPromptLayerOffset, viewport_w,
                                 viewport_h);
        (void)presenter.DrawText(out, c, kPromptTextX, kPromptNoTextY, kPromptFontPx, "No",
                                 !yes ? pal.accent : pal.text, kDefaultTextLayer + kPromptLayerOffset, viewport_w,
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

void RenderShop(const menu::ShopController& shop, const RetailUiPresenter& presenter, UiDrawBatch& out,
                const GameContent& content, const party::Inventory& inventory, WindowSkin skin, u32 tick,
                u32 viewport_w, u32 viewport_h, const party::PartyRoster* roster) {
    if (!shop.IsOpen()) return;

    constexpr f32 kFontPx = 10.0f;
    constexpr f32 kCursorPx = 9.0f;
    constexpr f32 kRowStepY = 14.0f;
    constexpr f32 kZennyPadX = 6.0f;
    constexpr f32 kZennyPadY = 3.0f;
    constexpr f32 kListCursorX = 22.0f;
    constexpr f32 kListTextX = 42.0f;
    constexpr f32 kRootStartY = 72.0f;
    const ViewportCanvas c = RetailUiPresenter::MakeCanvas(viewport_w, viewport_h);
    const SkinPalette pal = LookupSkinPalette(skin);

    const StrView trade_title = shop.IsBuying() ? StrView{"Buy"} : StrView{"Sell"};
    const StrView header_title = shop.Mode() == menu::ShopMode::Root ? StrView{"Welcome!"} : trade_title;
    presenter.DrawHeaderBar(out, skin, c, header_title, kDefaultWindowLayer, viewport_w, viewport_h);

    presenter.DrawWindow(out, skin, c,
                         {kRetailZennyWindowX, kRetailZennyWindowY, kRetailZennyWindowW, kRetailZennyWindowH},
                         kDefaultWindowLayer);
    (void)presenter.DrawText(out, c, kRetailZennyWindowX + kZennyPadX, kRetailZennyWindowY + kZennyPadY, kFontPx,
                             FormatStack("{} Z", inventory.currency).View(), pal.accent, kDefaultTextLayer, viewport_w,
                             viewport_h);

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
