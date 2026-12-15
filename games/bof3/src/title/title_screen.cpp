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

    const bool start_or_confirm = (pressed & (engine::sim::HostInputMenu | engine::sim::HostInputConfirm)) != 0u;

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
        mural_alpha_ = std::min(1.0f, static_cast<f32>(state_timer_) / 64.0f);
        if (state_timer_ >= kWaitFadeFrames) {
            state_ = TitleState::AdvanceFade;
            state_timer_ = 0u;
        }
        break;
    case TitleState::AdvanceFade:
        mural_scroll_ = std::min(kMuralEndScroll, mural_scroll_ + kMuralScrollStep);
        mural_alpha_ = std::max(0.0f, mural_alpha_ - (1.0f / 32.0f));
        primary_alpha_ = std::min(1.0f, primary_alpha_ + (4.0f / 128.0f));
        secondary_alpha_ = std::min(1.0f, secondary_alpha_ + (2.0f / 128.0f));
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

void TitleScreen::render(engine::sim::RenderFrameOutput& frame, Span<const engine::sim::RenderImage> art,
                         f32 ratio) const {
    frame.clear_color = {0.0f, 0.0f, 0.0f, 1.0f};
    const PsxCanvas c = make_psx_canvas(ratio);

    if (mural_alpha_ > 0.001f) {
        const Vec4 tint{mural_alpha_, mural_alpha_, mural_alpha_, 1.0f};
        draw_tinted_art(frame, art, UiArt::Mural, c.x(320.0f - mural_scroll_), c.y(24.0f), c.w(1024.0f), c.h(192.0f),
                        tint, 4u);
    }

    if (secondary_alpha_ > 0.001f) {
        const Vec4 sec{secondary_alpha_, secondary_alpha_, secondary_alpha_, 1.0f};
        draw_tinted_art(frame, art, UiArt::Numeral, c.x(26.0f), c.y(24.0f), c.w(288.0f), c.h(160.0f), sec, 6u);
        draw_tinted_art(frame, art, UiArt::Copyright, c.x(12.0f), c.y(200.0f), c.w(160.0f), c.h(16.0f), sec, 8u);
        draw_tinted_art(frame, art, UiArt::CopyrightLine2, c.x(12.0f), c.y(212.0f), c.w(304.0f), c.h(16.0f), sec, 8u);
    }

    if (primary_alpha_ > 0.001f) {
        const Vec4 pri{primary_alpha_, primary_alpha_, primary_alpha_, 1.0f};
        draw_tinted_art(frame, art, UiArt::Wordmark, c.x(-6.0f), c.y(28.0f), c.w(320.0f), c.h(128.0f), pri, 7u);
        draw_tinted_art(frame, art, UiArt::Trademark, c.x(262.0f), c.y(130.0f), c.w(12.0f), c.h(10.0f), pri, 8u);
    }

    if (state_ == TitleState::WaitStart && (counter_ & 0x20u) == 0u) {
        draw_tinted_art(frame, art, UiArt::PressStart, c.x(48.0f), c.y(184.0f), c.w(224.0f), c.h(16.0f),
                        Vec4{1.0f, 1.0f, 1.0f, 1.0f}, 9u);
    }

    if (fade_alpha_ > 0.001f) {
        rect(frame, 0.0f, 0.0f, 1.0f, 1.0f, Vec4{0.0f, 0.0f, 0.0f, fade_alpha_}, 50u);
    }
}

} // namespace bof3
