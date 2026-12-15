#pragma once

#include <bof3/game_state.hpp>
#include <openbof3/sdk/host_bridge.hpp>

#include "draw.hpp"

#include <algorithm>
#include <array>
#include <cmath>

namespace bof3 {

inline constexpr usize whelp_pose = 43;
inline constexpr usize pajamas_pose = 47;

[[nodiscard]] inline u32 actor_index(StrView name, u32 fallback) {
    constexpr std::array<StrView, 7> names{"Ryu", "Nina", "Rei", "Teepo", "Momo", "Peco", "Garr"};
    const auto* const it = std::ranges::find(names, name);
    return it == names.end() ? fallback : static_cast<u32>(it - names.begin());
}

inline void draw_sprite(engine::sim::RenderFrameOutput& frame, const engine::sim::RenderImage& sprite, Vec2 feet,
                        f32 height, f32 aspect, bool facing_left, u32 layer) {
    const f32 width = height / aspect * static_cast<f32>(sprite.width) / static_cast<f32>(sprite.height);
    const f32 w = facing_left ? width : -width;
    const auto pixels = sprite.view.empty() ? ByteSpan{sprite.rgba} : sprite.view;
    frame.images.push_back(
        {feet.x - w * 0.5f, feet.y - height, w, height, sprite.width, sprite.height, {}, layer, pixels});
}

inline void draw_actor(engine::sim::RenderFrameOutput& frame, Vec2 feet, f32 height, f32 aspect, u32 index,
                       bool facing_left, u32 layer, f32 stride = 0.0f) {
    // Three groups of poses from the catalog: rest, left step and right step.
    constexpr usize actors_per_pose = 9;
    usize pose = index;
    if (stride < -0.5f) pose += actors_per_pose;
    if (stride > 0.5f) pose += 2 * actors_per_pose;
    if (index < actors_per_pose && index < frame.sprites.size()) {
        const bool available = pose < frame.sprites.size() && !frame.sprites[pose].rgba.empty();
        const auto& sprite = frame.sprites[available ? pose : index];
        if (!sprite.rgba.empty() && sprite.height != 0u) {
            feet.y -= height * 0.045f * std::abs(stride);
            draw_sprite(frame, sprite, feet, height, aspect, facing_left, layer);
            return;
        }
    }
}

} // namespace bof3
