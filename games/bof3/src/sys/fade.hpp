#pragma once

#include <engine/base/math.hpp>

namespace bof3 {
using namespace core;

enum class FadeKind : u8 {
    None = 0,
    BlackIn,
    BlackOut,
    WhiteIn,
    WhiteOut,
};

// Screen fade transitions matching retail Game_Fade* step handlers.
struct FadeState {
    static constexpr u32 kDefaultFadeFrames = 16u;

    FadeKind kind = FadeKind::None;
    f32 alpha = 0.0f;
    f32 speed = 1.0f / static_cast<f32>(kDefaultFadeFrames);
    bool is_white = false;

    void Start(FadeKind fade_kind, u32 frames = kDefaultFadeFrames) noexcept;
    void Step() noexcept;
    [[nodiscard]] bool Idle() const noexcept;
    [[nodiscard]] Vec4 OverlayColor() const noexcept;
};

} // namespace bof3
