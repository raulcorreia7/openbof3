#include "title_overlay_internal.hpp"

#include <algorithm>

namespace bof3::ui {
[[nodiscard]] bool ShouldRenderNativeUiScreen(::core::u32 screen_bit) noexcept;
} // namespace bof3::ui

namespace bof3::ui::title {
namespace {

constexpr u32 kUiScreenBitTitle = 1u << 5u;
constexpr u32 kUiScreenBitSettings = 1u << 6u;
constexpr u32 kUiScreenBitSaveBrowser = 1u << 10u;

[[nodiscard]] sdk::ColorRGBA ToRgba(Vec4 v) noexcept {
    return {v.x, v.y, v.z, v.w};
}

} // namespace

void TitleOverlay::RenderTitleScreenUi(const ui::RetailUiPresenter& presenter, ui::UiDrawBatch& out,
                                       const ViewportCanvas& c) const {
    if (!ui::ShouldRenderNativeUiScreen(kUiScreenBitTitle)) return;
    out.SetClearColor({0.0f, 0.0f, 0.0f, 1.0f});
    if (m_mural_alpha > detail::kMinAlpha) {
        const ui::ChromeRect mr{detail::kMuralRect.x - m_mural_scroll, detail::kMuralRect.y, detail::kMuralRect.w,
                                detail::kMuralRect.h};
        (void)presenter.DrawArtSprite(out, UIArt::Mural, 0u, c, mr, {m_mural_alpha, m_mural_alpha, m_mural_alpha, 1.0f},
                                      detail::kLayerMural);
    }
    if (m_secondary_alpha > detail::kMinAlpha) {
        const sdk::ColorRGBA sec{m_secondary_alpha, m_secondary_alpha, m_secondary_alpha, 1.0f};
        (void)presenter.DrawArtSprite(out, UIArt::Numeral, 0u, c, detail::kNumeralRect, sec, detail::kLayerNumeral);
        (void)presenter.DrawArtSprite(out, UIArt::Copyright, 0u, c, detail::kCopyright1Rect, sec,
                                      detail::kLayerOverlay);
        (void)presenter.DrawArtSprite(out, UIArt::CopyrightLine2, 0u, c, detail::kCopyright2Rect, sec,
                                      detail::kLayerOverlay);
    }
    if (m_primary_alpha > detail::kMinAlpha) {
        const sdk::ColorRGBA pri{m_primary_alpha, m_primary_alpha, m_primary_alpha, 1.0f};
        (void)presenter.DrawArtSprite(out, UIArt::Wordmark, 0u, c, detail::kWordmarkRect, pri, detail::kLayerWordmark);
        (void)presenter.DrawArtSprite(out, UIArt::Trademark, 0u, c, detail::kTrademarkRect, pri, detail::kLayerOverlay);
    }
    if (m_anim_phase == TitleAnimPhase::WaitStart && (m_tick & detail::kBlinkMask) == 0u) {
        (void)presenter.DrawArtSprite(out, UIArt::PressStart, 0u, c, detail::kPressStartRect, {1.0f, 1.0f, 1.0f, 1.0f},
                                      detail::kLayerPrompt);
    }
    if (m_fade_alpha > detail::kMinAlpha) {
        out.PushQuad({0.0f, 0.0f, 1.0f, 1.0f}, {0.0f, 0.0f, 0.0f, m_fade_alpha}, detail::kLayerFade);
    }
}

void TitleOverlay::RenderStartMenuUi(const ui::RetailUiPresenter& presenter, ui::UiDrawBatch& out,
                                     const ViewportCanvas& c) const {
    if (!ui::ShouldRenderNativeUiScreen(kUiScreenBitTitle)) return;
    out.SetClearColor({0.0f, 0.0f, 0.0f, 1.0f});
    const sdk::ColorRGBA dim{detail::kDimAlpha, detail::kDimAlpha, detail::kDimAlpha, 1.0f};
    (void)presenter.DrawArtSprite(out, UIArt::Numeral, 0u, c, detail::kNumeralRect, dim, detail::kLayerNumeral);
    (void)presenter.DrawArtSprite(out, UIArt::Wordmark, 0u, c, detail::kWordmarkRect, dim, detail::kLayerWordmark);

    const sdk::ColorRGBA active{1.0f, 1.0f, 1.0f, 1.0f};
    const sdk::ColorRGBA idle{detail::kIdleOptionAlpha, detail::kIdleOptionAlpha, detail::kIdleOptionAlpha, 1.0f};
    (void)presenter.DrawArtSprite(out, UIArt::NewGame, 0u, c, detail::kNewGameRect,
                                  m_start_selection == 0u ? active : idle, detail::kLayerStartOption);
    (void)presenter.DrawArtSprite(out, UIArt::LoadGame, 0u, c, detail::kLoadGameRect,
                                  m_start_selection == 1u ? active : idle, detail::kLayerStartOption);
    const f32 cy =
        (m_start_selection == 0u ? detail::kNewGameRect.y : detail::kLoadGameRect.y) + detail::kStartCursorOffsetY;
    presenter.DrawHandCursor(out, c, detail::kStartCursorX, cy, detail::kFontPx, m_tick, detail::kLayerStartCursor);
}

void TitleOverlay::RenderLoadBrowserUi(const ui::RetailUiPresenter& presenter, ui::UiDrawBatch& out,
                                       const ViewportCanvas& c, const TitleConfigOptions& options, u32 viewport_w,
                                       u32 viewport_h) const {
    if (!ui::ShouldRenderNativeUiScreen(kUiScreenBitSaveBrowser)) return;
    RenderStartMenuUi(presenter, out, c);
    const ui::WindowSkin skin = detail::MakeSkin(options);
    const ui::SkinPalette pal = ui::LookupSkinPalette(skin);

    presenter.DrawWindow(out, skin, c, detail::kBrowserWindowRect, detail::kLayerBrowserWindow);
    const usize active_port = m_cards.ActivePort() == save::MemoryCardPort::Port2 ? 1u : 0u;
    presenter.DrawTabs(out, skin, c, detail::kBrowserTabsRect, detail::kPortTabs, active_port,
                       detail::kLayerStartCursor, viewport_w, viewport_h);

    const auto& slots = m_cards.ActiveSlots();
    const auto sel = static_cast<usize>(m_cards.SelectedSlot() - 1u);
    const usize scroll = sel >= detail::kVisibleBrowserSlots ? (sel - detail::kVisibleBrowserSlots + 1u) : 0u;
    const usize end = std::min(slots.size(), scroll + detail::kVisibleBrowserSlots);
    for (usize i = scroll; i < end; ++i) {
        const f32 y = detail::kBrowserRowStartY + static_cast<f32>(i - scroll) * detail::kBrowserRowStepY;
        const bool is_sel = (i == sel);
        if (is_sel) {
            presenter.DrawHandCursor(out, c, detail::kBrowserCursorX, y, detail::kSlotFontPx, m_tick,
                                     detail::kLayerCursor);
        }
        const Str line = detail::FormatBrowserSlotLine(slots[i], false);
        (void)presenter.DrawText(out, c, detail::kBrowserTextX, y, detail::kSlotFontPx, line,
                                 is_sel ? pal.accent : pal.text, detail::kLayerText, viewport_w, viewport_h);
    }
}

void TitleOverlay::RenderNameEntryUi(const ui::RetailUiPresenter& presenter, ui::UiDrawBatch& out,
                                     const ViewportCanvas& c, const TitleConfigOptions& options, u32 viewport_w,
                                     u32 viewport_h, u64 ryu_sprite_tex_id) const {
    if (!ui::ShouldRenderNativeUiScreen(kUiScreenBitTitle)) return;
    const ui::WindowSkin skin = detail::MakeSkin(options);
    presenter.DrawBackdrop(out, skin, c, detail::kLayerMural);
    const sdk::ColorRGBA white{1.0f, 1.0f, 1.0f, 1.0f};

    presenter.DrawWindow(out, skin, c, detail::kNameBannerRect, detail::kLayerWindow);
    (void)presenter.DrawText(out, c, detail::kNameBannerTextX, detail::kNameBannerTextY, detail::kFontPx,
                             "Default name: Ryu", white, detail::kLayerText, viewport_w, viewport_h);
    presenter.DrawWindow(out, skin, c, detail::kNameFieldRect, detail::kLayerWindow);
    (void)presenter.DrawPortrait(out, c, {.actor = ui::PortraitActor::Ryu}, detail::kNamePortraitX,
                                 detail::kNamePortraitY, detail::kNamePortraitH, m_tick, detail::kLayerPortrait);
    if (ryu_sprite_tex_id != 0u) {
        constexpr ui::ChromeRect kRyuSpriteRect{252.0f, 44.0f, 28.0f, 42.0f};
        constexpr u32 kSpinHalfPeriod = 16u;
        const bool flip_x = ((m_tick / kSpinHalfPeriod) & 1u) != 0u;
        (void)ui::RetailUiPresenter::DrawTextureSprite(out, ryu_sprite_tex_id, c, kRyuSpriteRect, white,
                                                       detail::kLayerPortrait, {0.0f, 0.0f}, {1.0f, 1.0f}, flip_x);
    }
    (void)presenter.DrawText(out, c, detail::kNameLabelX, detail::kNameHeaderY, detail::kSlotFontPx, "NAME",
                             ToRgba(detail::kNameHeaderColor), detail::kLayerText, viewport_w, viewport_h);
    (void)presenter.DrawText(out, c, detail::kNameLabelX, detail::kNameValueY, detail::kFontPx, m_name_draft, white,
                             detail::kLayerText, viewport_w, viewport_h);

    presenter.DrawWindow(out, skin, c, detail::kNameGridRect, detail::kLayerWindow);
    for (u32 r = 0u; r < kNameGridRows; ++r) {
        const f32 cy = detail::kNameGridOriginY + static_cast<f32>(r) * detail::kNameGridRowH;
        for (u32 col = 0u; col < kNameGridCols; ++col) {
            const f32 cx = detail::NameGridX(col);
            if (r >= detail::kCommandRowStart && col == detail::kCommandColStart) {
                const auto tint = ToRgba(r <= detail::kCommandRowBack ? detail::kEditCmdColor : detail::kExitCmdColor);
                (void)presenter.DrawText(out, c, cx, cy, detail::kFontPx,
                                         detail::kNameCommands[r - detail::kCommandRowStart], tint, detail::kLayerText,
                                         viewport_w, viewport_h);
                continue;
            }
            if (r >= detail::kCommandRowStart && col == detail::kCommandColMax) continue;
            if (const char ch = detail::kNameGrid[r][col]; ch != ' ') {
                (void)presenter.DrawText(out, c, cx, cy, detail::kFontPx, Str(1u, ch), white, detail::kLayerText,
                                         viewport_w, viewport_h);
            }
        }
    }
    presenter.DrawHandCursor(out, c, detail::NameGridX(m_name_col) - detail::kNameGridCellW,
                             detail::kNameGridOriginY + static_cast<f32>(m_name_row) * detail::kNameGridRowH +
                                 detail::kStartCursorOffsetY,
                             detail::kFontPx, m_tick, detail::kLayerCursor);
}

void TitleOverlay::RenderConfigUi(const ui::RetailUiPresenter& presenter, ui::UiDrawBatch& out, const ViewportCanvas& c,
                                  const TitleConfigOptions& options, u32 viewport_w, u32 viewport_h) const {
    if (!ui::ShouldRenderNativeUiScreen(kUiScreenBitSettings)) return;
    const ui::WindowSkin skin = detail::MakeSkin(options);
    presenter.DrawBackdrop(out, skin, c, detail::kLayerMural);
    presenter.DrawWindow(out, skin, c, detail::kConfigWindowRect, detail::kLayerWindow);

    const auto sel_lbl = ToRgba(detail::kConfigSelLabelColor);
    const auto idle_lbl = ToRgba(detail::kConfigIdleLabelColor);
    const auto sel_val = ToRgba(detail::kConfigSelValueColor);
    const auto idle_val = ToRgba(detail::kConfigIdleValueColor);
    (void)presenter.DrawText(out, c, detail::kConfigTitleX, detail::kConfigTitleY, detail::kFontPx, "Config",
                             ToRgba(detail::kConfigTitleColor), detail::kLayerText, viewport_w, viewport_h);

    const auto rows = detail::MakeConfigRows(options);
    constexpr f32 kDividerX = 148.0f;
    constexpr f32 kDividerW = 1.0f;
    constexpr f32 kDividerH = static_cast<f32>(detail::kConfigOptionCount) * detail::kConfigRowStepY - 4.0f;
    constexpr sdk::ColorRGBA kDividerColor{0.68f, 0.70f, 0.74f, 0.75f};
    out.PushQuad({c.X(kDividerX), c.Y(detail::kConfigRowStartY), c.W(kDividerW), c.H(kDividerH)}, kDividerColor,
                 detail::kLayerText - 1u);

    constexpr auto kSpeedChoices = std::to_array<StrView>({"Slow", "Normal", "Fast"});
    constexpr auto kColorChoices = std::to_array<StrView>({"Stone", "Blue", "Green", "Amber"});
    constexpr auto kBgChoices = std::to_array<StrView>({"T1", "T2", "T3", "T4"});
    constexpr auto kSoundChoices = std::to_array<StrView>({"Stereo", "Mono"});
    constexpr auto kRunChoices = std::to_array<StrView>({"Off", "On"});
    constexpr auto kPadChoices = std::to_array<StrView>({"Type A", "Type B"});

    const auto draw_choices = [&](f32 y, Span<const StrView> choices, usize active_idx, bool row_sel) {
        constexpr sdk::ColorRGBA kChoiceMutedColor{0.58f, 0.60f, 0.65f, 1.0f};
        constexpr f32 kChoiceStartX = 156.0f;
        constexpr f32 kChoiceFontPx = 8.5f;
        constexpr f32 kChoiceAreaW = 122.0f;
        const f32 step = kChoiceAreaW / static_cast<f32>(choices.size());
        for (usize j = 0u; j < choices.size(); ++j) {
            const bool active = (j == active_idx);
            sdk::ColorRGBA col = kChoiceMutedColor;
            if (active) col = row_sel ? sel_val : idle_val;
            (void)presenter.DrawText(out, c, kChoiceStartX + static_cast<f32>(j) * step, y, kChoiceFontPx, choices[j],
                                     col, detail::kLayerText, viewport_w, viewport_h);
        }
    };

    constexpr u32 kRowSound = 3u;
    constexpr u32 kRowAutorun = 4u;
    for (u32 i = 0u; i < detail::kConfigOptionCount; ++i) {
        const f32 y = detail::kConfigRowStartY + static_cast<f32>(i) * detail::kConfigRowStepY;
        const bool sel = (m_config_row == i);
        (void)presenter.DrawText(out, c, detail::kConfigLabelX, y, detail::kFontPx, rows[i].first,
                                 sel ? sel_lbl : idle_lbl, detail::kLayerText, viewport_w, viewport_h);
        if (i == 0u) {
            draw_choices(y, kSpeedChoices, options.message_speed % kSpeedChoices.size(), sel);
        } else if (i == 1u) {
            draw_choices(y, kColorChoices, options.window_style % kColorChoices.size(), sel);
        } else if (i == 2u) {
            draw_choices(y, kBgChoices, options.window_clut % kBgChoices.size(), sel);
        } else if (i == kRowSound) {
            draw_choices(y, kSoundChoices, options.mono_sound ? 1u : 0u, sel);
        } else if (i == kRowAutorun) {
            draw_choices(y, kRunChoices, options.autorun ? 1u : 0u, sel);
        } else {
            draw_choices(y, kPadChoices, options.controller_preset == 0u ? 0u : 1u, sel);
        }
    }
    const bool start_sel = (m_config_row == kConfigRowCount - 1u);
    constexpr StrView kStartLabel = "Start";
    const f32 start_w = ui::MeasureProportionalTextPx(presenter.FontMetrics(), kStartLabel, detail::kFontPx);
    const f32 start_x = detail::kConfigWindowRect.x + std::max(8.0f, (detail::kConfigWindowRect.w - start_w) * 0.5f);
    (void)presenter.DrawText(out, c, start_x, detail::kConfigStartY, detail::kFontPx, kStartLabel,
                             start_sel ? sel_lbl : idle_lbl, detail::kLayerText, viewport_w, viewport_h);
    const f32 cy = start_sel ? detail::kConfigCursorStartY
                             : (detail::kConfigRowStartY + static_cast<f32>(m_config_row) * detail::kConfigRowStepY +
                                detail::kConfigCursorRowOffsetY);
    constexpr f32 kStartCursorGapPx = 20.0f;
    presenter.DrawHandCursor(out, c, start_sel ? (start_x - kStartCursorGapPx) : detail::kConfigCursorRowX, cy,
                             detail::kFontPx, m_tick, detail::kLayerCursor);
}

void TitleOverlay::Render(const ui::RetailUiPresenter& presenter, ui::UiDrawBatch& out,
                          const TitleConfigOptions& options, u32 viewport_w, u32 viewport_h, u64 ryu_sprite_tex_id,
                          u64 fmv_tex_id) const {
    const ViewportCanvas c = ui::RetailUiPresenter::MakeCanvas(viewport_w, viewport_h);
    switch (m_stage) {
    case TitleStage::LogoFmv:
    case TitleStage::OpeningFmv:
        out.SetClearColor({0.0f, 0.0f, 0.0f, 1.0f});
        if (fmv_tex_id != 0u) {
            (void)ui::RetailUiPresenter::DrawTextureSprite(out, fmv_tex_id, c,
                                                           {0.0f, 0.0f, kVirtualCanvasWidthPx, kVirtualCanvasHeightPx},
                                                           {1.0f, 1.0f, 1.0f, 1.0f}, detail::kLayerMural);
        }
        break;
    case TitleStage::TitleScreen:
        RenderTitleScreenUi(presenter, out, c);
        break;
    case TitleStage::StartMenu:
        RenderStartMenuUi(presenter, out, c);
        break;
    case TitleStage::LoadBrowser:
        RenderLoadBrowserUi(presenter, out, c, options, viewport_w, viewport_h);
        break;
    case TitleStage::NameEntry:
        RenderNameEntryUi(presenter, out, c, options, viewport_w, viewport_h, ryu_sprite_tex_id);
        break;
    case TitleStage::Config:
        RenderConfigUi(presenter, out, c, options, viewport_w, viewport_h);
        break;
    }
}

} // namespace bof3::ui::title
