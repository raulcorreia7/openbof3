#include "title_overlay_internal.hpp"

#include <algorithm>
#include <utility>

namespace bof3::overlays::title {
namespace {

[[nodiscard]] u32 BindArt(sim::RenderFrameOutput& frame, const sim::RenderImage& img) {
    if (img.width == 0u || img.height == 0u || img.rgba.empty()) return 0u;
    frame.images.push_back({0.0f, 0.0f, 0.0f, 0.0f, img.width, img.height, {}, 0u, img.rgba});
    return static_cast<u32>(frame.images.size());
}

void DrawArtRect(sim::RenderFrameOutput& frame, Span<const sim::RenderImage> art, const ViewportCanvas& c, UIArt id,
                 ui::ChromeRect r, Vec4 tint, u32 layer) {
    const usize idx = std::to_underlying(id);
    const f32 x = c.X(r.x);
    const f32 y = c.Y(r.y);
    const f32 w = c.W(r.w);
    const f32 h = c.H(r.h);
    if (idx >= art.size() || w <= 0.0f || h <= 0.0f) return;
    const auto& img = art[idx];
    const u32 tex = BindArt(frame, img);
    if (tex == 0u) return;
    const Vec2 a{x, y};
    const Vec2 b{x + w, y + h};
    const Vec2 pt_c{b.x, a.y};
    const Vec2 d{a.x, b.y};
    const Vec2 uv0{0.0f, 0.0f};
    const Vec2 uv1{static_cast<f32>(img.width), static_cast<f32>(img.height)};
    const Vec2 u{uv1.x, uv0.y};
    const Vec2 v{uv0.x, uv1.y};
    frame.triangles.push_back({a, pt_c, d, tint, layer, tex, uv0, u, v, sim::BlendMode::Alpha});
    frame.triangles.push_back({pt_c, b, d, tint, layer, tex, u, uv1, v, sim::BlendMode::Alpha});
}

void EmitText(sim::RenderFrameOutput& frame, Span<const sim::RenderImage> art, const ui::BitmapFontMetrics& metrics,
              const ViewportCanvas& c, f32 lx, f32 ly, f32 h_px, StrView text, Vec4 color, u32 layer, u32 vp_w,
              u32 vp_h) {
    const u32 emitted =
        ui::DrawProportionalText(frame, art, metrics, c.X(lx), c.Y(ly), c.H(h_px), text, color, layer, vp_w, vp_h);
    if (emitted == 0u && !text.empty()) {
        frame.labels.push_back({c.X(lx), c.Y(ly), c.H(h_px), Str{text}, color, layer});
    }
}

} // namespace

void TitleOverlay::RenderTitleScreen(sim::RenderFrameOutput& frame, Span<const sim::RenderImage> art,
                                     f32 aspect_ratio) const {
    frame.clear_color = {0.0f, 0.0f, 0.0f, 1.0f};
    const ViewportCanvas c = MakeViewportCanvas(aspect_ratio);
    if (m_mural_alpha > detail::kMinAlpha) {
        const ui::ChromeRect mr{detail::kMuralRect.x - m_mural_scroll, detail::kMuralRect.y, detail::kMuralRect.w,
                                detail::kMuralRect.h};
        DrawArtRect(frame, art, c, UIArt::Mural, mr, {m_mural_alpha, m_mural_alpha, m_mural_alpha, 1.0f},
                    detail::kLayerMural);
    }
    if (m_secondary_alpha > detail::kMinAlpha) {
        const Vec4 sec{m_secondary_alpha, m_secondary_alpha, m_secondary_alpha, 1.0f};
        DrawArtRect(frame, art, c, UIArt::Numeral, detail::kNumeralRect, sec, detail::kLayerNumeral);
        DrawArtRect(frame, art, c, UIArt::Copyright, detail::kCopyright1Rect, sec, detail::kLayerOverlay);
        DrawArtRect(frame, art, c, UIArt::CopyrightLine2, detail::kCopyright2Rect, sec, detail::kLayerOverlay);
    }
    if (m_primary_alpha > detail::kMinAlpha) {
        const Vec4 pri{m_primary_alpha, m_primary_alpha, m_primary_alpha, 1.0f};
        DrawArtRect(frame, art, c, UIArt::Wordmark, detail::kWordmarkRect, pri, detail::kLayerWordmark);
        DrawArtRect(frame, art, c, UIArt::Trademark, detail::kTrademarkRect, pri, detail::kLayerOverlay);
    }
    if (m_anim_phase == TitleAnimPhase::WaitStart && (m_tick & detail::kBlinkMask) == 0u) {
        DrawArtRect(frame, art, c, UIArt::PressStart, detail::kPressStartRect, Vec4{1.0f}, detail::kLayerPrompt);
    }
    if (m_fade_alpha > detail::kMinAlpha) {
        frame.quads.push_back({0.0f,
                               0.0f,
                               1.0f,
                               1.0f,
                               {0.0f, 0.0f, 0.0f, m_fade_alpha},
                               0.0f,
                               detail::kLayerFade,
                               sim::BlendMode::Alpha});
    }
}

void TitleOverlay::RenderStartMenu(sim::RenderFrameOutput& frame, Span<const sim::RenderImage> art,
                                   f32 aspect_ratio) const {
    frame.clear_color = {0.0f, 0.0f, 0.0f, 1.0f};
    const ViewportCanvas c = MakeViewportCanvas(aspect_ratio);
    const Vec4 dim{detail::kDimAlpha, detail::kDimAlpha, detail::kDimAlpha, 1.0f};
    DrawArtRect(frame, art, c, UIArt::Numeral, detail::kNumeralRect, dim, detail::kLayerNumeral);
    DrawArtRect(frame, art, c, UIArt::Wordmark, detail::kWordmarkRect, dim, detail::kLayerWordmark);

    const Vec4 idle{detail::kIdleOptionAlpha, detail::kIdleOptionAlpha, detail::kIdleOptionAlpha, 1.0f};
    DrawArtRect(frame, art, c, UIArt::NewGame, detail::kNewGameRect, m_start_selection == 0u ? Vec4{1.0f} : idle,
                detail::kLayerStartOption);
    DrawArtRect(frame, art, c, UIArt::LoadGame, detail::kLoadGameRect, m_start_selection == 1u ? Vec4{1.0f} : idle,
                detail::kLayerStartOption);
    const f32 cy =
        (m_start_selection == 0u ? detail::kNewGameRect.y : detail::kLoadGameRect.y) + detail::kStartCursorOffsetY;
    ui::DrawRetailHandCursor(frame, art, c, detail::kStartCursorX, cy, detail::kFontPx, m_tick,
                             detail::kLayerStartCursor);
}

void TitleOverlay::RenderLoadBrowser(sim::RenderFrameOutput& frame, ui::ChromeDrawBuffer& chrome,
                                     Span<const sim::RenderImage> art, f32 aspect_ratio,
                                     const TitleConfigOptions& options) const {
    RenderStartMenu(frame, art, aspect_ratio);
    const ViewportCanvas c = MakeViewportCanvas(aspect_ratio);
    const ui::WindowSkin skin = detail::MakeSkin(options);
    const ui::NineSliceTextures tex = ui::BindUIArtNineSlice(frame, art, skin);
    const ui::SkinPalette pal = ui::LookupSkinPalette(skin);

    ui::DrawChromeWindow(chrome, skin, c, detail::kBrowserWindowRect, tex, detail::kLayerBrowserWindow);
    const usize active_port = m_cards.ActivePort() == save::MemoryCardPort::Port2 ? 1u : 0u;
    ui::DrawChromeTabs(chrome, skin, c, detail::kBrowserTabsRect, detail::kPortTabs, active_port, tex,
                       detail::kLayerStartCursor);

    const auto& slots = m_cards.ActiveSlots();
    const auto sel = static_cast<usize>(m_cards.SelectedSlot() - 1u);
    const usize scroll = sel >= detail::kVisibleBrowserSlots ? (sel - detail::kVisibleBrowserSlots + 1u) : 0u;
    const usize end = std::min(slots.size(), scroll + detail::kVisibleBrowserSlots);
    for (usize i = scroll; i < end; ++i) {
        const f32 y = detail::kBrowserRowStartY + static_cast<f32>(i - scroll) * detail::kBrowserRowStepY;
        const bool is_sel = (i == sel);
        if (is_sel) {
            ui::DrawHandCursor(chrome, c, detail::kBrowserCursorX, y, detail::kSlotFontPx, m_tick, tex,
                               detail::kLayerCursor);
        }
        const Str line = detail::FormatBrowserSlotLine(slots[i], true);
        ui::DrawChromeText(chrome, c, detail::kBrowserTextX, y, detail::kSlotFontPx, line,
                           is_sel ? pal.accent : pal.text, detail::kLayerText);
    }
}

void TitleOverlay::RenderNameEntry(sim::RenderFrameOutput& frame, Span<const sim::RenderImage> art,
                                   const ui::BitmapFontMetrics& font_metrics, f32 aspect_ratio,
                                   const TitleConfigOptions& options, u32 viewport_w, u32 viewport_h) const {
    frame.clear_color = {0.0f, 0.0f, 0.0f, 1.0f};
    const ViewportCanvas c = MakeViewportCanvas(aspect_ratio);
    const ui::WindowSkin skin = detail::MakeSkin(options);

    ui::DrawRetailWindow(frame, art, skin, c, detail::kNameBannerRect, detail::kLayerWindow);
    EmitText(frame, art, font_metrics, c, detail::kNameBannerTextX, detail::kNameBannerTextY, detail::kFontPx,
             "Default name: Ryu", Vec4{1.0f}, detail::kLayerText, viewport_w, viewport_h);

    ui::DrawRetailWindow(frame, art, skin, c, detail::kNameFieldRect, detail::kLayerWindow);
    (void)ui::DrawDialoguePortrait(frame, art, c, {.actor = ui::PortraitActor::Ryu}, detail::kNamePortraitX,
                                   detail::kNamePortraitY, detail::kNamePortraitH, m_tick, detail::kLayerPortrait);
    EmitText(frame, art, font_metrics, c, detail::kNameLabelX, detail::kNameHeaderY, detail::kSlotFontPx, "NAME",
             detail::kNameHeaderColor, detail::kLayerText, viewport_w, viewport_h);
    EmitText(frame, art, font_metrics, c, detail::kNameLabelX, detail::kNameValueY, detail::kFontPx, m_name_draft,
             Vec4{1.0f}, detail::kLayerText, viewport_w, viewport_h);

    ui::DrawRetailWindow(frame, art, skin, c, detail::kNameGridRect, detail::kLayerWindow);
    for (u32 r = 0u; r < kNameGridRows; ++r) {
        const f32 cy = detail::kNameGridOriginY + static_cast<f32>(r) * detail::kNameGridRowH;
        for (u32 col = 0u; col < kNameGridCols; ++col) {
            const f32 cx = detail::NameGridX(col);
            if (r >= detail::kCommandRowStart && col == detail::kCommandColStart) {
                const Vec4 tint = r <= detail::kCommandRowBack ? detail::kEditCmdColor : detail::kExitCmdColor;
                EmitText(frame, art, font_metrics, c, cx, cy, detail::kFontPx,
                         detail::kNameCommands[r - detail::kCommandRowStart], tint, detail::kLayerText, viewport_w,
                         viewport_h);
                continue;
            }
            if (r >= detail::kCommandRowStart && col == detail::kCommandColMax) continue;
            if (const char ch = detail::kNameGrid[r][col]; ch != ' ') {
                EmitText(frame, art, font_metrics, c, cx, cy, detail::kFontPx, Str(1u, ch), Vec4{1.0f},
                         detail::kLayerText, viewport_w, viewport_h);
            }
        }
    }
    ui::DrawRetailHandCursor(frame, art, c, detail::NameGridX(m_name_col) - detail::kNameGridCellW,
                             detail::kNameGridOriginY + static_cast<f32>(m_name_row) * detail::kNameGridRowH +
                                 detail::kStartCursorOffsetY,
                             detail::kFontPx, m_tick, detail::kLayerCursor);
}

void TitleOverlay::RenderConfig(sim::RenderFrameOutput& frame, Span<const sim::RenderImage> art,
                                const ui::BitmapFontMetrics& font_metrics, f32 aspect_ratio,
                                const TitleConfigOptions& options, u32 viewport_w, u32 viewport_h) const {
    frame.clear_color = {0.0f, 0.0f, 0.0f, 1.0f};
    const ViewportCanvas c = MakeViewportCanvas(aspect_ratio);
    ui::DrawRetailWindow(frame, art, detail::MakeSkin(options), c, detail::kConfigWindowRect, detail::kLayerWindow);
    EmitText(frame, art, font_metrics, c, detail::kConfigTitleX, detail::kConfigTitleY, detail::kFontPx, "Config",
             detail::kConfigTitleColor, detail::kLayerText, viewport_w, viewport_h);

    const auto rows = detail::MakeConfigRows(options);
    for (u32 i = 0u; i < detail::kConfigOptionCount; ++i) {
        const f32 y = detail::kConfigRowStartY + static_cast<f32>(i) * detail::kConfigRowStepY;
        const bool sel = (m_config_row == i);
        EmitText(frame, art, font_metrics, c, detail::kConfigLabelX, y, detail::kFontPx, rows[i].first,
                 sel ? detail::kConfigSelLabelColor : detail::kConfigIdleLabelColor, detail::kLayerText, viewport_w,
                 viewport_h);
        EmitText(frame, art, font_metrics, c, detail::kConfigValueX, y, detail::kFontPx, rows[i].second,
                 sel ? detail::kConfigSelValueColor : detail::kConfigIdleValueColor, detail::kLayerText, viewport_w,
                 viewport_h);
    }
    const bool start_sel = (m_config_row == kConfigRowCount - 1u);
    EmitText(frame, art, font_metrics, c, detail::kConfigStartX, detail::kConfigStartY, detail::kFontPx, "Start",
             start_sel ? detail::kConfigSelLabelColor : detail::kConfigIdleLabelColor, detail::kLayerText, viewport_w,
             viewport_h);
    const f32 cy = start_sel ? detail::kConfigCursorStartY
                             : (detail::kConfigRowStartY + static_cast<f32>(m_config_row) * detail::kConfigRowStepY +
                                detail::kConfigCursorRowOffsetY);
    ui::DrawRetailHandCursor(frame, art, c, start_sel ? detail::kConfigCursorStartX : detail::kConfigCursorRowX, cy,
                             detail::kFontPx, m_tick, detail::kLayerCursor);
}

void TitleOverlay::Render(sim::RenderFrameOutput& frame, ui::ChromeDrawBuffer& chrome, Span<const sim::RenderImage> art,
                          const ui::BitmapFontMetrics& font_metrics, f32 aspect_ratio,
                          const TitleConfigOptions& options, u32 viewport_w, u32 viewport_h) const {
    switch (m_stage) {
    case TitleStage::LogoFmv:
    case TitleStage::OpeningFmv:
        m_fmv.Render(frame, aspect_ratio, 2u);
        break;
    case TitleStage::TitleScreen:
        RenderTitleScreen(frame, art, aspect_ratio);
        break;
    case TitleStage::StartMenu:
        RenderStartMenu(frame, art, aspect_ratio);
        break;
    case TitleStage::LoadBrowser:
        RenderLoadBrowser(frame, chrome, art, aspect_ratio, options);
        break;
    case TitleStage::NameEntry:
        RenderNameEntry(frame, art, font_metrics, aspect_ratio, options, viewport_w, viewport_h);
        break;
    case TitleStage::Config:
        RenderConfig(frame, art, font_metrics, aspect_ratio, options, viewport_w, viewport_h);
        break;
    }
}

} // namespace bof3::overlays::title
