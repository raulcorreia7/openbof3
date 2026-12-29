#pragma once

#include <bof3/render/ui/retail_ui_presenter.hpp>

namespace bof3::ui::detail {

[[nodiscard]] inline ChromeRect ToNorm(const ViewportCanvas& c, ChromeRect r) noexcept {
    return {c.X(r.x), c.Y(r.y), c.W(r.w), c.H(r.h)};
}

[[nodiscard]] inline sdk::SpriteDraw MakeScreenSprite(u64 tex_id, ChromeRect norm_rect, sdk::ColorRGBA tint, u32 layer,
                                                      Vec2 uv_min, Vec2 uv_max, bool mirror) noexcept {
    return sdk::SpriteDraw{
        .position = {norm_rect.x, norm_rect.y, 0.0f},
        .size = {norm_rect.w, norm_rect.h},
        .pivot = {0.0f, 0.0f},
        .uv_min = {uv_min.x, uv_min.y},
        .uv_max = {uv_max.x, uv_max.y},
        .color = tint,
        .texture_id = tex_id,
        .brightmap_id = 0u,
        .layer = layer,
        .blend = sdk::kBlendAlpha,
        .world_space = false,
        .mirror = mirror,
        .depth_test = false,
        .depth_write = false,
        .flash = false,
    };
}

} // namespace bof3::ui::detail
