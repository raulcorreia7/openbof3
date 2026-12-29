#include <bof3/render/ui/retail_ui_presenter.hpp>
#include <bof3/render/ui/widgets_render.hpp>
#include <bof3/systems/battle/command_ring.hpp>

#include "widgets_internal.hpp"

#include <algorithm>
#include <cmath>

namespace bof3::ui {

[[nodiscard]] bool ShouldRenderNativeUiScreen(::core::u32 screen_bit) noexcept;

namespace {

using namespace ::core;

constexpr u32 kUiScreenBitBattleHud = 1u << 1u;

constexpr f32 kQuarterTurnRad = math::kPi * 0.5f;
constexpr f32 kSelectedScale = 1.18f;
constexpr f32 kSelectedBobPx = 2.0f;
constexpr f32 kUnselectedAlpha = 0.72f;
constexpr usize kObserveCellIndex = 7u;
constexpr usize kTacticalCellStart = 8u;
// Okabe-Ito CVD-safe palette (#009E73 heal, #F0E442 crit, #56B4E9 AP).
constexpr sdk::ColorRGBA kOkabeItoHealColor{0.0f, 158.0f / 255.0f, 115.0f / 255.0f, 1.0f};
constexpr sdk::ColorRGBA kOkabeItoCritColor{240.0f / 255.0f, 228.0f / 255.0f, 66.0f / 255.0f, 1.0f};
constexpr sdk::ColorRGBA kBattleApLineColor{86.0f / 255.0f, 180.0f / 255.0f, 233.0f / 255.0f, 1.0f};

// SMPTE ST 2046-1 safe zones on 320x240 logical coordinates: 90% Title Safe (5% margin), 93% Action Safe (3.5%).
constexpr f32 kLogicalCanvasW = 320.0f;
constexpr f32 kLogicalCanvasH = 240.0f;
constexpr f32 kTitleSafeMarginFrac = 0.05f;
constexpr f32 kActionSafeMarginFrac = 0.035f;

[[nodiscard]] constexpr ChromeRect ClampToSafeZone(ChromeRect rect, f32 margin_frac) noexcept {
    const f32 min_x = kLogicalCanvasW * margin_frac;
    const f32 min_y = kLogicalCanvasH * margin_frac;
    const f32 max_x = kLogicalCanvasW - min_x;
    const f32 max_y = kLogicalCanvasH - min_y;
    const f32 safe_w = max_x - min_x;
    const f32 safe_h = max_y - min_y;
    rect.w = std::clamp(rect.w, 0.0f, safe_w);
    rect.h = std::clamp(rect.h, 0.0f, safe_h);
    rect.x = std::clamp(rect.x, min_x, max_x - rect.w);
    rect.y = std::clamp(rect.y, min_y, max_y - rect.h);
    return rect;
}

[[nodiscard]] constexpr ChromeRect ClampToTitleSafe(ChromeRect rect) noexcept {
    return ClampToSafeZone(rect, kTitleSafeMarginFrac);
}

[[nodiscard]] constexpr ChromeRect ClampToActionSafe(ChromeRect rect) noexcept {
    return ClampToSafeZone(rect, kActionSafeMarginFrac);
}

[[nodiscard]] constexpr ChromeRect ComputePartyCardRect(usize index, battle::BattleHudLayout layout, f32 card_w,
                                                        f32 card_h, f32 card_gap) noexcept {
    constexpr f32 kCardY = 202.0f;
    constexpr f32 kCardStartX = 18.0f;
    constexpr f32 kCardRightEdgeX = 302.0f;
    constexpr usize kCardsPerRow = 3u;
    if (layout == battle::BattleHudLayout::Guardian2Plus1) {
        const f32 left_x = kCardStartX;
        const f32 right_x = kCardRightEdgeX - card_w;
        const f32 row_step = card_h + card_gap;
        if (index == 0u) return ClampToTitleSafe({left_x, kCardY, card_w, card_h});
        if (index == 1u) return ClampToTitleSafe({right_x, kCardY, card_w, card_h});
        if (index == 2u) return ClampToTitleSafe({right_x, kCardY - row_step, card_w, card_h});
        const bool right_side = (index % 2u == 0u);
        const usize stack_row = (index - 1u) / 2u;
        const f32 cx = right_side ? right_x : left_x;
        const f32 cy = kCardY - static_cast<f32>(stack_row) * row_step;
        return ClampToTitleSafe({cx, cy, card_w, card_h});
    }
    const usize row = index / kCardsPerRow;
    const usize col = index % kCardsPerRow;
    const f32 cx = kCardStartX + static_cast<f32>(col) * (card_w + card_gap);
    const f32 cy = kCardY - static_cast<f32>(row) * (card_h + 2.0f);
    return ClampToActionSafe({cx, cy, card_w, card_h});
}

void RenderBattlePopups(const RetailUiPresenter& presenter, UiDrawBatch& out, const ViewportCanvas& c,
                        const battle::BattleHudView& hud, u32 viewport_w, u32 viewport_h) {
    constexpr f32 kPopupFontPx = 11.0f;
    constexpr u32 kPopupLayerOffset = 3u;
    constexpr sdk::ColorRGBA kDmgColor{1.0f, 1.0f, 1.0f, 1.0f};
    constexpr usize kPopupTextCap = 32u;
    for (const auto& pop : hud.popups) {
        StackText<kPopupTextCap> text_buf{};
        StrView text = "MISS";
        sdk::ColorRGBA col = kDmgColor;
        if (!pop.miss) {
            if (pop.heal) {
                text_buf = FormatStack<kPopupTextCap>("+{}", pop.amount);
                col = kOkabeItoHealColor;
            } else {
                text_buf = FormatStack<kPopupTextCap>("{}", pop.amount);
                if (pop.critical) col = kOkabeItoCritColor;
            }
            text = text_buf.View();
        }
        (void)presenter.DrawText(out, c, pop.logical_x, pop.logical_y, kPopupFontPx, text, col,
                                 kDefaultCursorLayer + kPopupLayerOffset, viewport_w, viewport_h);
    }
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
    const auto win = ScrollListWindow::Compute(hud.submenu.entries.size(), hud.submenu.selected_index, visible_cap);
    for (usize i = win.start; i < win.end; ++i) {
        const f32 ry = submenu_y + kSubmenuRowStartY + static_cast<f32>(i - win.start) * kSubmenuRowH;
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

} // namespace

void RenderCommandRing(const battle::CommandRing& ring, const RetailUiPresenter& presenter, UiDrawBatch& out,
                       f32 center_lx, f32 center_ly, WindowSkin skin, u32 tick, u32 viewport_w, u32 viewport_h) {
    if (!ShouldRenderNativeUiScreen(kUiScreenBitBattleHud)) return;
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

void RenderBattleHud(const RetailUiPresenter& presenter, UiDrawBatch& out, const battle::BattleHudView& hud,
                     WindowSkin skin, u32 tick, u32 viewport_w, u32 viewport_h) {
    if (!ShouldRenderNativeUiScreen(kUiScreenBitBattleHud)) return;
    constexpr f32 kCardW = 92.0f;
    constexpr f32 kCardH = 24.0f;
    constexpr f32 kCardGap = 4.0f;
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

    const usize count = hud.party.size();
    for (usize i = 0u; i < count; ++i) {
        const auto& card = hud.party[i];
        const ChromeRect card_rect = ComputePartyCardRect(i, hud.layout, kCardW, kCardH, kCardGap);
        const f32 cx = card_rect.x;
        const f32 cy = card_rect.y;
        presenter.DrawWindow(out, skin, c, card_rect, kDefaultWindowLayer);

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

} // namespace bof3::ui
