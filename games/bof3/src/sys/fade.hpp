#pragma once

#include <engine/core/types.hpp>

namespace bof3 {
using namespace engine::types;

enum class FadeKind : u8 {
    None = 0,
    BlackIn,
    BlackOut,
    WhiteIn,
    WhiteOut,
};

// Screen fade transitions matching retail Game_Fade* step handlers.
struct FadeState {
    FadeKind kind = FadeKind::None;
    f32 alpha = 0.0f;
    f32 speed = 1.0f / 16.0f;
    bool is_white = false;

    void start(FadeKind fade_kind, u32 frames = 16u) noexcept;
    void step() noexcept;
    [[nodiscard]] bool idle() const noexcept;
    [[nodiscard]] Vec4 overlay_color() const noexcept;
};

} // namespace bof3
