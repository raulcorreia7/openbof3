#pragma once

#include "mod_menu_view_internal.hpp"

#include <algorithm>
#include <utility>
#include <vector>

namespace client::detail {

inline constexpr u32 kBackdropLayer = kModMenuBackdropLayer;
inline constexpr u32 kShapeLayer = kModMenuShapeLayer;
inline constexpr u32 kLabelLayer = kModMenuLabelLayer;

inline constexpr Vec4 kScrim{0.015f, 0.020f, 0.030f, 0.86f};
inline constexpr Vec4 kShadow{0.0f, 0.0f, 0.0f, 0.45f};
inline constexpr Vec4 kPanelBorder{0.40f, 0.48f, 0.62f, 0.68f};
inline constexpr Vec4 kPanelFill{0.045f, 0.055f, 0.075f, 0.97f};
inline constexpr Vec4 kHeaderFill{0.075f, 0.095f, 0.130f, 0.95f};
inline constexpr Vec4 kAccent{0.95f, 0.72f, 0.30f, 1.0f};
inline constexpr Vec4 kAccentSoft{0.95f, 0.78f, 0.48f, 0.92f};
inline constexpr Vec4 kSelectionFill{0.16f, 0.21f, 0.30f, 0.96f};
inline constexpr Vec4 kDivider{0.30f, 0.35f, 0.44f, 0.45f};
inline constexpr Vec4 kStatusFill{0.10f, 0.125f, 0.17f, 0.90f};
inline constexpr Vec4 kStatusText{1.0f, 0.86f, 0.50f, 1.0f};
inline constexpr Vec4 kTextPrimary{0.95f, 0.96f, 0.98f, 1.0f};
inline constexpr Vec4 kTextRow{0.86f, 0.89f, 0.94f, 1.0f};
inline constexpr Vec4 kTextSecondary{0.70f, 0.74f, 0.80f, 1.0f};
inline constexpr Vec4 kTextMuted{0.56f, 0.60f, 0.68f, 1.0f};
inline constexpr Vec4 kTextValue{0.86f, 0.90f, 0.96f, 1.0f};
inline constexpr Vec4 kTextAccent{1.0f, 0.88f, 0.60f, 1.0f};

struct DrawSurface {
    std::vector<sim::RenderQuad2D>& quads;
    std::vector<sim::RenderLabel>& labels;
    f32 width;
    f32 height;

    void Quad(f32 x, f32 y, f32 w, f32 h, Vec4 color, u32 layer) const {
        if (w <= 0.0f || h <= 0.0f) return;
        const f32 x0 = std::clamp(x, 0.0f, width);
        const f32 y0 = std::clamp(y, 0.0f, height);
        const f32 x1 = std::clamp(x + w, 0.0f, width);
        const f32 y1 = std::clamp(y + h, 0.0f, height);
        if (x1 <= x0 || y1 <= y0) return;

        sim::RenderQuad2D out;
        out.x = x0 / width;
        out.y = y0 / height;
        out.w = (x1 - x0) / width;
        out.h = (y1 - y0) / height;
        out.rgba = color;
        out.depth = 0.0f;
        out.layer = layer;
        out.blend = sim::BlendMode::Alpha;
        quads.push_back(out);
    }

    void Label(f32 x, f32 y, f32 font_px, StrView text, Vec4 color, u32 layer) const {
        if (text.empty() || font_px <= 0.0f) return;
        const f32 clamped_font = std::min(font_px, height);
        const f32 x_px = std::clamp(x, 0.0f, width);
        const f32 y_px = std::clamp(y, 0.0f, std::max(0.0f, height - clamped_font));

        sim::RenderLabel out;
        out.x = std::clamp(x_px / width, 0.0f, 1.0f);
        out.height = std::clamp(clamped_font / height, 0.0f, 1.0f);
        out.y = std::clamp(y_px / height, 0.0f, std::max(0.0f, 1.0f - out.height));
        out.text = Str(text);
        out.rgba = color;
        out.layer = layer;
        labels.push_back(std::move(out));
    }

    void FittedLabel(f32 x, f32 y, f32 font_px, StrView text, f32 max_width, Vec4 color, u32 layer) const {
        if (max_width <= 0.0f) return;
        const Str fitted = FitText(text, max_width, font_px);
        if (fitted.empty()) return;
        Label(x, y, font_px, fitted, color, layer);
    }
};

void DrawRows(const DrawSurface& surface, const DrawerMetrics& m, const ModMenuPage& page, f32 rows_top,
              f32 rows_avail);

} // namespace client::detail
