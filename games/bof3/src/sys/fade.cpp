#include "fade.hpp"

#include <algorithm>

namespace bof3 {

void FadeState::start(FadeKind fade_kind, u32 frames) noexcept {
    kind = fade_kind;
    speed = 1.0f / static_cast<f32>(std::max(frames, 1u));
    is_white = (fade_kind == FadeKind::WhiteIn || fade_kind == FadeKind::WhiteOut);
    switch (fade_kind) {
    case FadeKind::None:
        alpha = 0.0f;
        break;
    case FadeKind::BlackIn:
    case FadeKind::WhiteIn:
        alpha = 1.0f;
        break;
    case FadeKind::BlackOut:
    case FadeKind::WhiteOut:
        alpha = 0.0f;
        break;
    }
}

void FadeState::step() noexcept {
    switch (kind) {
    case FadeKind::None:
        return;
    case FadeKind::BlackIn:
    case FadeKind::WhiteIn:
        alpha = std::max(0.0f, alpha - speed);
        if (alpha <= 0.0f) kind = FadeKind::None;
        return;
    case FadeKind::BlackOut:
    case FadeKind::WhiteOut:
        alpha = std::min(1.0f, alpha + speed);
        if (alpha >= 1.0f) kind = FadeKind::None;
        return;
    }
}

bool FadeState::idle() const noexcept {
    return kind == FadeKind::None;
}

Vec4 FadeState::overlay_color() const noexcept {
    if (alpha <= 0.0f) return {0.0f, 0.0f, 0.0f, 0.0f};
    const f32 c = is_white ? 1.0f : 0.0f;
    return {c, c, c, std::clamp(alpha, 0.0f, 1.0f)};
}

} // namespace bof3
