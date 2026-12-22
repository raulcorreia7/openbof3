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

void TitleScreen::reset() noexcept {
    state_ = TitleState::Begin;
    counter_ = 0u;
    state_timer_ = 0u;
    mural_scroll_ = kMuralStartScroll;
    mural_alpha_ = 0.0f;
    primary_alpha_ = 0.0f;
    secondary_alpha_ = 0.0f;
    fade_alpha_ = 0.0f;
}

TitleResult TitleScreen::tick(u32 pressed) noexcept {
    ++counter_;
    ++state_timer_;

    const bool start_or_confirm = (pressed & (sim::HostInputMenu | sim::HostInputConfirm)) != 0u;

    if (state_ < TitleState::WaitStart && start_or_confirm) {
        state_ = TitleState::WaitStart;
        counter_ = 0u;
        state_timer_ = 0u;
        mural_alpha_ = 0.0f;
        primary_alpha_ = 1.0f;
        secondary_alpha_ = 1.0f;
        fade_alpha_ = 0.0f;
        return TitleResult::Active;
    }

    switch (state_) {
    case TitleState::Begin:
        state_ = TitleState::WaitFade;
        state_timer_ = 0u;
        mural_scroll_ = kMuralStartScroll;
        mural_alpha_ = 0.0f;
        primary_alpha_ = 0.0f;
        secondary_alpha_ = 0.0f;
        fade_alpha_ = 0.0f;
        break;
    case TitleState::WaitFade:
        mural_scroll_ = std::min(kMuralEndScroll, mural_scroll_ + kMuralScrollStep);
        mural_alpha_ = std::min(1.0f, static_cast<f32>(state_timer_) / kMuralFadeInFrames);
        if (state_timer_ >= kWaitFadeFrames) {
            state_ = TitleState::AdvanceFade;
            state_timer_ = 0u;
        }
        break;
    case TitleState::AdvanceFade:
        mural_scroll_ = std::min(kMuralEndScroll, mural_scroll_ + kMuralScrollStep);
        mural_alpha_ = std::max(0.0f, mural_alpha_ - kMuralFadeOutStep);
        primary_alpha_ = std::min(1.0f, primary_alpha_ + kPrimaryFadeInStep);
        secondary_alpha_ = std::min(1.0f, secondary_alpha_ + kSecondaryFadeInStep);
        if (primary_alpha_ >= 1.0f && secondary_alpha_ >= 1.0f) {
            state_ = TitleState::WaitStart;
            counter_ = 0u;
            state_timer_ = 0u;
            mural_alpha_ = 0.0f;
        }
        break;
    case TitleState::WaitStart:
        if (start_or_confirm) {
            state_ = TitleState::FadeOut;
            state_timer_ = 0u;
        } else if (state_timer_ >= kAttractTimeoutFrames) {
            return TitleResult::StartAttract;
        }
        break;
    case TitleState::FadeOut:
        fade_alpha_ = std::min(1.0f, static_cast<f32>(state_timer_) / static_cast<f32>(kFadeOutFrames));
        if (state_timer_ >= kFadeOutFrames) {
            state_ = TitleState::Leave;
            state_timer_ = 0u;
        }
        break;
    case TitleState::Leave:
        return TitleResult::OpenStartMenu;
    }

    return TitleResult::Active;
}

void TitleScreen::render(sim::RenderFrameOutput& frame, Span<const sim::RenderImage> art, f32 ratio) const {
    frame.clear_color = {0.0f, 0.0f, 0.0f, 1.0f};
    const ViewportCanvas c = MakeViewportCanvas(ratio);

    if (mural_alpha_ > kMinVisibleAlpha) {
        const Vec4 tint{mural_alpha_, mural_alpha_, mural_alpha_, 1.0f};
        draw_tinted_art(frame, art, UIArt::Mural, c.x(kMuralBaseX - mural_scroll_), c.y(kMuralY), c.w(kMuralWidth),
                        c.h(kMuralHeight), tint, kTitleMuralLayer);
    }

    if (secondary_alpha_ > kMinVisibleAlpha) {
        const Vec4 sec{secondary_alpha_, secondary_alpha_, secondary_alpha_, 1.0f};
        draw_tinted_art(frame, art, UIArt::Numeral, c.x(kNumeralX), c.y(kNumeralY), c.w(kNumeralWidth),
                        c.h(kNumeralHeight), sec, kTitleNumeralLayer);
        draw_tinted_art(frame, art, UIArt::Copyright, c.x(kCopyrightX), c.y(kCopyrightLine1Y),
                        c.w(kCopyrightLine1Width), c.h(kCopyrightHeight), sec, kTitleOverlayLayer);
        draw_tinted_art(frame, art, UIArt::CopyrightLine2, c.x(kCopyrightX), c.y(kCopyrightLine2Y),
                        c.w(kCopyrightLine2Width), c.h(kCopyrightHeight), sec, kTitleOverlayLayer);
    }

    if (primary_alpha_ > kMinVisibleAlpha) {
        const Vec4 pri{primary_alpha_, primary_alpha_, primary_alpha_, 1.0f};
        draw_tinted_art(frame, art, UIArt::Wordmark, c.x(kWordmarkX), c.y(kWordmarkY), c.w(kWordmarkWidth),
                        c.h(kWordmarkHeight), pri, kTitleWordmarkLayer);
        draw_tinted_art(frame, art, UIArt::Trademark, c.x(kTrademarkX), c.y(kTrademarkY), c.w(kTrademarkWidth),
                        c.h(kTrademarkHeight), pri, kTitleOverlayLayer);
    }

    if (state_ == TitleState::WaitStart && (counter_ & kPressStartBlinkMask) == 0u) {
        draw_tinted_art(frame, art, UIArt::PressStart, c.x(kPressStartX), c.y(kPressStartY), c.w(kPressStartWidth),
                        c.h(kPressStartHeight), Vec4{1.0f, 1.0f, 1.0f, 1.0f}, kTitlePromptLayer);
    }

    if (fade_alpha_ > kMinVisibleAlpha) {
        rect(frame, 0.0f, 0.0f, 1.0f, 1.0f, Vec4{0.0f, 0.0f, 0.0f, fade_alpha_}, kTitleFadeLayer);
    }
}

} // namespace bof3
