#pragma once

#include <bof3/ui_art.hpp>
#include <openbof3/sdk/host_bridge.hpp>

namespace bof3 {

using namespace engine::types;
using engine::core::Str;
using engine::core::StrView;
using engine::sim::BlendMode;
using engine::sim::HostBridge;
using engine::sim::RenderFrameOutput;
using engine::sim::RenderImage;

inline void rect(RenderFrameOutput& frame, f32 x, f32 y, f32 w, f32 h, Vec4 color, u32 layer = 10u,
                 BlendMode blend = BlendMode::Alpha) {
    if (w <= 0.0f || h <= 0.0f) return;
    frame.quads.push_back({x, y, w, h, color, 0.0f, layer, blend});
}

inline void label(RenderFrameOutput& frame, f32 x, f32 y, f32 height, StrView text, Vec4 color = Vec4{1.0f},
                  u32 layer = 20u) {
    frame.labels.push_back({x, y, height, Str(text), color, layer});
}

[[nodiscard]] u32 bind_art(RenderFrameOutput& frame, const RenderImage& img);

void quad(RenderFrameOutput& frame, u32 texture, Vec2 a, Vec2 b, Vec2 start, Vec2 end, Vec4 color, u32 layer,
          BlendMode blend = BlendMode::Alpha);

void draw_tinted_art(RenderFrameOutput& frame, Span<const RenderImage> art, UiArt id, f32 x, f32 y, f32 w, f32 h,
                     Vec4 tint, u32 layer, BlendMode blend = BlendMode::Alpha);

void draw_sprite(RenderFrameOutput& frame, const RenderImage& sprite, Vec2 feet, f32 height, f32 ratio,
                 bool facing_left, u32 layer);

void draw_cursor_art(RenderFrameOutput& frame, Span<const RenderImage> art, f32 ratio, f32 x, f32 y, f32 height,
                     u32 layer = 16u);

void draw_portrait_art(RenderFrameOutput& frame, Span<const RenderImage> art, f32 ratio, u32 actor, f32 x, f32 y,
                       f32 height, u32 layer = 15u);

void draw_icon8_art(RenderFrameOutput& frame, Span<const RenderImage> art, f32 ratio, u32 icon_id, f32 x, f32 y,
                    f32 height, u32 layer = 15u);

void draw_gauge(RenderFrameOutput& frame, f32 x, f32 y, f32 width, f32 height, f32 fill_ratio, Vec4 fill_color,
                u32 layer = 14u);

void draw_menu_backdrop(RenderFrameOutput& frame, Span<const RenderImage> art, f32 ratio, u32 layer = 9u);

void draw_window_art(RenderFrameOutput& frame, Span<const RenderImage> art, f32 ratio, f32 x, f32 y, f32 width,
                     f32 height, u32 layer = 10u, bool ornate = false);

void draw_panel_box(RenderFrameOutput& frame, Span<const RenderImage> art, f32 ratio, f32 x, f32 y, f32 width,
                    f32 height, u32 layer = 10u, bool emphasized = false);

void apply_menu_font(RenderFrameOutput& frame, Span<const RenderImage> art, u32 viewport_w, u32 viewport_h);

} // namespace bof3
