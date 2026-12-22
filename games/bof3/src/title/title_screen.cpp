#include "title/title_screen.hpp"

#include "ui/canvas.hpp"

#include <algorithm>

namespace bof3 {

namespace {

constexpr f32 kMuralStartScroll = 200.0f;
constexpr f32 kMuralScrollStep = 2.0f;
constexpr f32 kMuralEndScroll = 1024.0f;
constexpr u32 kWaitFadeFrames = 128u;
constexpr u32 kFadeOutFrames = 16u;
constexpr u32 kAttractTimeoutFrames = 1800u;
constexpr f32 kMuralFadeInFrames = 64.0f;
constexpr f32 kMuralFadeOutStep = 1.0f / 32.0f;
constexpr f32 kPrimaryFadeInStep = 4.0f / 128.0f;
constexpr f32 kSecondaryFadeInStep = 2.0f / 128.0f;
constexpr f32 kMinVisibleAlpha = 0.001f;
constexpr u32 kPressStartBlinkMask = 0x20u;
constexpr u32 kTitleMuralLayer = 4u;
constexpr u32 kTitleNumeralLayer = 6u;
constexpr u32 kTitleWordmarkLayer = 7u;
constexpr u32 kTitleOverlayLayer = 8u;
constexpr u32 kTitlePromptLayer = 9u;
constexpr u32 kTitleFadeLayer = 50u;
constexpr f32 kMuralBaseX = 320.0f;
constexpr f32 kMuralY = 24.0f;
constexpr f32 kMuralWidth = 1024.0f;
constexpr f32 kMuralHeight = 192.0f;
constexpr f32 kNumeralX = 26.0f;
constexpr f32 kNumeralY = 24.0f;
constexpr f32 kNumeralWidth = 288.0f;
constexpr f32 kNumeralHeight = 160.0f;
constexpr f32 kCopyrightX = 12.0f;
constexpr f32 kCopyrightLine1Y = 200.0f;
constexpr f32 kCopyrightLine2Y = 212.0f;
constexpr f32 kCopyrightLine1Width = 160.0f;
constexpr f32 kCopyrightLine2Width = 304.0f;
constexpr f32 kCopyrightHeight = 16.0f;
constexpr f32 kWordmarkX = -6.0f;
constexpr f32 kWordmarkY = 28.0f;
constexpr f32 kWordmarkWidth = 320.0f;
constexpr f32 kWordmarkHeight = 128.0f;
constexpr f32 kTrademarkX = 262.0f;
constexpr f32 kTrademarkY = 130.0f;
constexpr f32 kTrademarkWidth = 12.0f;
constexpr f32 kTrademarkHeight = 10.0f;
constexpr f32 kPressStartX = 48.0f;
constexpr f32 kPressStartY = 184.0f;
constexpr f32 kPressStartWidth = 224.0f;
constexpr f32 kPressStartHeight = 16.0f;

} // namespace

void TitleScreen::Reset() noexcept {
    m_state = TitleState::Begin;
    m_counter = 0u;
    m_state_timer = 0u;
    m_mural_scroll = kMuralStartScroll;
    m_mural_alpha = 0.0f;
    m_primary_alpha = 0.0f;
    m_secondary_alpha = 0.0f;
    m_fade_alpha = 0.0f;
}

TitleResult TitleScreen::Tick(u32 pressed) noexcept {
    ++m_counter;
    ++m_state_timer;

    const bool start_or_confirm = (pressed & (sim::HostInputMenu | sim::HostInputConfirm)) != 0u;

    if (m_state < TitleState::WaitStart && start_or_confirm) {
        m_state = TitleState::WaitStart;
        m_counter = 0u;
        m_state_timer = 0u;
        m_mural_alpha = 0.0f;
        m_primary_alpha = 1.0f;
        m_secondary_alpha = 1.0f;
        m_fade_alpha = 0.0f;
        return TitleResult::Active;
    }

    switch (m_state) {
    case TitleState::Begin:
        m_state = TitleState::WaitFade;
        m_state_timer = 0u;
        m_mural_scroll = kMuralStartScroll;
        m_mural_alpha = 0.0f;
        m_primary_alpha = 0.0f;
        m_secondary_alpha = 0.0f;
        m_fade_alpha = 0.0f;
        break;
    case TitleState::WaitFade:
        m_mural_scroll = std::min(kMuralEndScroll, m_mural_scroll + kMuralScrollStep);
        m_mural_alpha = std::min(1.0f, static_cast<f32>(m_state_timer) / kMuralFadeInFrames);
        if (m_state_timer >= kWaitFadeFrames) {
            m_state = TitleState::AdvanceFade;
            m_state_timer = 0u;
        }
        break;
    case TitleState::AdvanceFade:
        m_mural_scroll = std::min(kMuralEndScroll, m_mural_scroll + kMuralScrollStep);
        m_mural_alpha = std::max(0.0f, m_mural_alpha - kMuralFadeOutStep);
        m_primary_alpha = std::min(1.0f, m_primary_alpha + kPrimaryFadeInStep);
        m_secondary_alpha = std::min(1.0f, m_secondary_alpha + kSecondaryFadeInStep);
        if (m_primary_alpha >= 1.0f && m_secondary_alpha >= 1.0f) {
            m_state = TitleState::WaitStart;
            m_counter = 0u;
            m_state_timer = 0u;
            m_mural_alpha = 0.0f;
        }
        break;
    case TitleState::WaitStart:
        if (start_or_confirm) {
            m_state = TitleState::FadeOut;
            m_state_timer = 0u;
        } else if (m_state_timer >= kAttractTimeoutFrames) {
            return TitleResult::StartAttract;
        }
        break;
    case TitleState::FadeOut:
        m_fade_alpha = std::min(1.0f, static_cast<f32>(m_state_timer) / static_cast<f32>(kFadeOutFrames));
        if (m_state_timer >= kFadeOutFrames) {
            m_state = TitleState::Leave;
            m_state_timer = 0u;
        }
        break;
    case TitleState::Leave:
        return TitleResult::OpenStartMenu;
    }

    return TitleResult::Active;
}

void TitleScreen::Render(sim::RenderFrameOutput& frame, Span<const sim::RenderImage> art, f32 ratio) const {
    frame.clear_color = {0.0f, 0.0f, 0.0f, 1.0f};
    const ViewportCanvas c = MakeViewportCanvas(ratio);

    if (m_mural_alpha > kMinVisibleAlpha) {
        const Vec4 tint{m_mural_alpha, m_mural_alpha, m_mural_alpha, 1.0f};
        DrawTintedArt(frame, art, UIArt::Mural, c.X(kMuralBaseX - m_mural_scroll), c.Y(kMuralY), c.W(kMuralWidth),
                      c.H(kMuralHeight), tint, kTitleMuralLayer);
    }

    if (m_secondary_alpha > kMinVisibleAlpha) {
        const Vec4 sec{m_secondary_alpha, m_secondary_alpha, m_secondary_alpha, 1.0f};
        DrawTintedArt(frame, art, UIArt::Numeral, c.X(kNumeralX), c.Y(kNumeralY), c.W(kNumeralWidth),
                      c.H(kNumeralHeight), sec, kTitleNumeralLayer);
        DrawTintedArt(frame, art, UIArt::Copyright, c.X(kCopyrightX), c.Y(kCopyrightLine1Y), c.W(kCopyrightLine1Width),
                      c.H(kCopyrightHeight), sec, kTitleOverlayLayer);
        DrawTintedArt(frame, art, UIArt::CopyrightLine2, c.X(kCopyrightX), c.Y(kCopyrightLine2Y),
                      c.W(kCopyrightLine2Width), c.H(kCopyrightHeight), sec, kTitleOverlayLayer);
    }

    if (m_primary_alpha > kMinVisibleAlpha) {
        const Vec4 pri{m_primary_alpha, m_primary_alpha, m_primary_alpha, 1.0f};
        DrawTintedArt(frame, art, UIArt::Wordmark, c.X(kWordmarkX), c.Y(kWordmarkY), c.W(kWordmarkWidth),
                      c.H(kWordmarkHeight), pri, kTitleWordmarkLayer);
        DrawTintedArt(frame, art, UIArt::Trademark, c.X(kTrademarkX), c.Y(kTrademarkY), c.W(kTrademarkWidth),
                      c.H(kTrademarkHeight), pri, kTitleOverlayLayer);
    }

    if (m_state == TitleState::WaitStart && (m_counter & kPressStartBlinkMask) == 0u) {
        DrawTintedArt(frame, art, UIArt::PressStart, c.X(kPressStartX), c.Y(kPressStartY), c.W(kPressStartWidth),
                      c.H(kPressStartHeight), Vec4{1.0f, 1.0f, 1.0f, 1.0f}, kTitlePromptLayer);
    }

    if (m_fade_alpha > kMinVisibleAlpha) {
        Rect(frame, 0.0f, 0.0f, 1.0f, 1.0f, Vec4{0.0f, 0.0f, 0.0f, m_fade_alpha}, kTitleFadeLayer);
    }
}

} // namespace bof3
