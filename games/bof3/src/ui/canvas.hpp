#pragma once

#include <bof3/schema/ui_art.hpp>
#include <openbof/sdk/host_bridge.hpp>

namespace bof3 {

using namespace core;
using core::Str;
using core::StrView;
using sim::BlendMode;
using sim::HostBridge;
using sim::RenderFrameOutput;
using sim::RenderImage;

inline constexpr u32 kCanvasBackdropLayer = 9u;
inline constexpr u32 kCanvasWindowLayer = 10u;
inline constexpr u32 kCanvasGaugeLayer = 14u;
inline constexpr u32 kCanvasArtLayer = 15u;
inline constexpr u32 kCanvasCursorLayer = 16u;
inline constexpr u32 kCanvasLabelLayer = 20u;

inline void Rect(RenderFrameOutput& frame, f32 x, f32 y, f32 w, f32 h, Vec4 color, u32 layer = kCanvasWindowLayer,
                 BlendMode blend = BlendMode::Alpha) {
    if (w <= 0.0f || h <= 0.0f) return;
    frame.quads.push_back({x, y, w, h, color, 0.0f, layer, blend});
}

inline void Label(RenderFrameOutput& frame, f32 x, f32 y, f32 height, StrView text, Vec4 color = Vec4{1.0f},
                  u32 layer = kCanvasLabelLayer) {
    frame.labels.push_back({x, y, height, Str(text), color, layer});
}

[[nodiscard]] u32 BindArt(RenderFrameOutput& frame, const RenderImage& img);

void Quad(RenderFrameOutput& frame, u32 texture, Vec2 a, Vec2 b, Vec2 start, Vec2 end, Vec4 color, u32 layer,
          BlendMode blend = BlendMode::Alpha);

void DrawTintedArt(RenderFrameOutput& frame, Span<const RenderImage> art, UIArt id, f32 x, f32 y, f32 w, f32 h,
                   Vec4 tint, u32 layer, BlendMode blend = BlendMode::Alpha);

void DrawSprite(RenderFrameOutput& frame, const RenderImage& sprite, Vec2 feet, f32 height, f32 ratio, bool facing_left,
                u32 layer);

void DrawCursorArt(RenderFrameOutput& frame, Span<const RenderImage> art, f32 ratio, f32 x, f32 y, f32 height,
                   u32 layer = kCanvasCursorLayer);

void DrawPortraitArt(RenderFrameOutput& frame, Span<const RenderImage> art, f32 ratio, u32 actor, f32 x, f32 y,
                     f32 height, u32 layer = kCanvasArtLayer);

void DrawIcon8Art(RenderFrameOutput& frame, Span<const RenderImage> art, f32 ratio, u32 icon_id, f32 x, f32 y,
                  f32 height, u32 layer = kCanvasArtLayer);

void DrawGauge(RenderFrameOutput& frame, f32 x, f32 y, f32 width, f32 height, f32 fill_ratio, Vec4 fill_color,
               u32 layer = kCanvasGaugeLayer);

void DrawMenuBackdrop(RenderFrameOutput& frame, Span<const RenderImage> art, f32 ratio,
                      u32 layer = kCanvasBackdropLayer);

void DrawWindowArt(RenderFrameOutput& frame, Span<const RenderImage> art, f32 ratio, f32 x, f32 y, f32 width,
                   f32 height, u32 layer = kCanvasWindowLayer, bool ornate = false);

void DrawPanelBox(RenderFrameOutput& frame, Span<const RenderImage> art, f32 ratio, f32 x, f32 y, f32 width, f32 height,
                  u32 layer = kCanvasWindowLayer, bool emphasized = false);

void ApplyMenuFont(RenderFrameOutput& frame, Span<const RenderImage> art, u32 viewport_w, u32 viewport_h);

} // namespace bof3
