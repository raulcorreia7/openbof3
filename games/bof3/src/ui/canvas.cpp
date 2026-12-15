#include "canvas.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <utility>
#include <vector>

namespace bof3 {
namespace {

Vec3 style_base_wash(u32 style) {
    static constexpr std::array<Vec3, 5> washes{{
        {0.080f, 0.085f, 0.095f},
        {0.055f, 0.075f, 0.145f},
        {0.040f, 0.105f, 0.065f},
        {0.125f, 0.055f, 0.055f},
        {0.075f, 0.055f, 0.155f},
    }};
    return washes[std::min(style, 4u)];
}

Vec3 style_bevel_color(Span<const RenderImage> art, u32 style) {
    static constexpr std::array<Vec3, 5> fallback{{
        {41.0f / 255.0f, 41.0f / 255.0f, 41.0f / 255.0f},
        {32.0f / 255.0f, 32.0f / 255.0f, 41.0f / 255.0f},
        {24.0f / 255.0f, 49.0f / 255.0f, 24.0f / 255.0f},
        {41.0f / 255.0f, 32.0f / 255.0f, 24.0f / 255.0f},
        {32.0f / 255.0f, 32.0f / 255.0f, 49.0f / 255.0f},
    }};
    const auto slot = std::to_underlying(UiArt::StyleColors);
    if (art.size() > slot && art[slot].width > style && art[slot].height >= 1u &&
        art[slot].rgba.size() >= (usize{style} + 1u) * 4u) {
        const usize off = usize{style} * 4u;
        const f32 r = static_cast<f32>(std::to_integer<u8>(art[slot].rgba[off + 0u])) / 255.0f;
        const f32 g = static_cast<f32>(std::to_integer<u8>(art[slot].rgba[off + 1u])) / 255.0f;
        const f32 b = static_cast<f32>(std::to_integer<u8>(art[slot].rgba[off + 2u])) / 255.0f;
        if (std::max({r, g, b}) > 0.01f) return {r, g, b};
    }
    return fallback[std::min(style, 4u)];
}

// Retail Menu_DrawWindowFrame 9-slice gilded parchment outer surround.
bool draw_ornate_frame(RenderFrameOutput& frame, Span<const RenderImage> art, f32 safe_ratio, f32 x, f32 y, f32 width,
                       f32 height, u32 layer) {
    const auto corners = std::to_underlying(UiArt::FrameCorners);
    const auto edges = std::to_underlying(UiArt::FrameEdges);
    if (width < 0.08f || height < 0.08f || art.size() < edges + 4u) return false;
    for (u32 i = 0; i < 4u; ++i) {
        if (art[corners + i].width < 16u || art[corners + i].height < 16u || art[edges + i].width < 8u ||
            art[edges + i].height < 8u)
            return false;
    }

    const f32 unit_y = 1.0f / 240.0f;
    const f32 unit_x = unit_y / safe_ratio;
    const f32 fx0 = x - 3.0f * unit_x;
    const f32 fy0 = y - 4.0f * unit_y;
    const f32 fx1 = x + width + 3.0f * unit_x;
    const f32 fy1 = y + height + 3.0f * unit_y;
    const f32 inner_left = fx0 + 16.0f * unit_x;
    const f32 inner_right = fx1 - 13.0f * unit_x;
    const f32 inner_top = fy0 + 16.0f * unit_y;
    const f32 inner_bottom = fy1 - 15.0f * unit_y;
    if (inner_right < inner_left || inner_bottom < inner_top) return false;

    constexpr Vec4 tint{1.08f, 1.06f, 1.02f, 1.0f};
    const f32 edge_w = 8.0f * unit_x;
    const f32 edge_h = 8.0f * unit_y;
    const f32 corner_w = 16.0f * unit_x;
    const f32 corner_h = 16.0f * unit_y;

    const u32 top_tex = bind_art(frame, art[edges + 0u]);
    const u32 bot_tex = bind_art(frame, art[edges + 1u]);
    const u32 h_tiles = static_cast<u32>(std::ceil((inner_right - inner_left) / edge_w));
    for (u32 col = 0u; col < h_tiles; ++col) {
        const f32 cx = inner_left + static_cast<f32>(col) * edge_w;
        const f32 sw = std::min(edge_w, inner_right - cx);
        if (sw <= 0.0f) break;
        const f32 du = 7.98f * (sw / edge_w);
        quad(frame, top_tex, {cx, fy0}, {cx + sw, fy0 + edge_h}, {0.01f, 0.01f}, {0.01f + du, 7.99f}, tint, layer);
        quad(frame, bot_tex, {cx, fy1 - 7.0f * unit_y}, {cx + sw, fy1 + unit_y}, {0.01f, 0.01f}, {0.01f + du, 7.99f},
             tint, layer);
    }

    const u32 left_tex = bind_art(frame, art[edges + 2u]);
    const u32 right_tex = bind_art(frame, art[edges + 3u]);
    const u32 v_tiles = static_cast<u32>(std::ceil((inner_bottom - inner_top) / edge_h));
    for (u32 row = 0u; row < v_tiles; ++row) {
        const f32 cy = inner_top + static_cast<f32>(row) * edge_h;
        const f32 sh = std::min(edge_h, inner_bottom - cy);
        if (sh <= 0.0f) break;
        const f32 dv = 7.98f * (sh / edge_h);
        quad(frame, left_tex, {fx0, cy}, {fx0 + edge_w, cy + sh}, {0.01f, 0.01f}, {7.99f, 0.01f + dv}, tint, layer);
        quad(frame, right_tex, {fx1 - 5.0f * unit_x, cy}, {fx1 + 3.0f * unit_x, cy + sh}, {0.01f, 0.01f},
             {7.99f, 0.01f + dv}, tint, layer);
    }

    const u32 tl_tex = bind_art(frame, art[corners + 0u]);
    const u32 tr_tex = bind_art(frame, art[corners + 1u]);
    const u32 bl_tex = bind_art(frame, art[corners + 2u]);
    const u32 br_tex = bind_art(frame, art[corners + 3u]);
    quad(frame, tl_tex, {fx0, fy0}, {fx0 + corner_w, fy0 + corner_h}, {0.01f, 0.01f}, {15.99f, 15.99f}, tint, layer);
    quad(frame, tr_tex, {inner_right, fy0}, {inner_right + corner_w, fy0 + corner_h}, {0.01f, 0.01f}, {15.99f, 15.99f},
         tint, layer);
    quad(frame, bl_tex, {fx0, inner_bottom}, {fx0 + corner_w, inner_bottom + corner_h}, {0.01f, 0.01f},
         {15.99f, 15.99f}, tint, layer);
    quad(frame, br_tex, {inner_right, inner_bottom}, {inner_right + corner_w, inner_bottom + corner_h}, {0.01f, 0.01f},
         {15.99f, 15.99f}, tint, layer);
    return true;
}

constexpr u32 kBlankGlyph = 3u * 31u;

Opt<u32> next_cell(StrView& text) {
    constexpr std::array<StrView, 4> arrows{"↑", "↓", "←", "→"};
    for (usize i = 0; i < arrows.size(); ++i) {
        if (!text.starts_with(arrows[i])) continue;
        text.remove_prefix(arrows[i].size());
        return 75u + static_cast<u32>(i);
    }
    const char c = text.front();
    text.remove_prefix(1);
    if (c == ' ') return kBlankGlyph;
    if (c >= 'A' && c <= 'Z') return static_cast<u32>(c - 'A') + 17u;
    if (c >= 'a' && c <= 'z') return static_cast<u32>(c - 'a') + 49u;
    if (c >= '0' && c <= '9') return static_cast<u32>(c - '0');
    if (c == '?') return 44u;
    if (c == '!') return 45u;
    if (c == '+') return 91u;
    if (c == '~') return 92u;
    constexpr StrView punctuation = "(),-./=";
    const auto index = punctuation.find(c);
    if (index != StrView::npos) return static_cast<u32>(index) + 10u;
    return std::nullopt;
}

} // namespace

u32 bind_art(RenderFrameOutput& frame, const RenderImage& img) {
    frame.images.push_back({0.0f, 0.0f, 0.0f, 0.0f, img.width, img.height, {}, 0u, img.rgba});
    return static_cast<u32>(frame.images.size());
}

void quad(RenderFrameOutput& frame, u32 texture, Vec2 a, Vec2 b, Vec2 start, Vec2 end, Vec4 color, u32 layer,
          BlendMode blend) {
    const Vec2 c{b.x, a.y};
    const Vec2 d{a.x, b.y};
    const Vec2 u{end.x, start.y};
    const Vec2 v{start.x, end.y};
    frame.triangles.push_back({a, c, d, color, layer, texture, start, u, v, blend});
    frame.triangles.push_back({c, b, d, color, layer, texture, u, end, v, blend});
}

void draw_tinted_art(RenderFrameOutput& frame, Span<const RenderImage> art, UiArt id, f32 x, f32 y, f32 w, f32 h,
                     Vec4 tint, u32 layer, BlendMode blend) {
    const usize index = std::to_underlying(id);
    if (index >= art.size() || w <= 0.0f || h <= 0.0f) return;
    const auto& img = art[index];
    if (!img.width || !img.height) return;
    const u32 tex = bind_art(frame, img);
    quad(frame, tex, {x, y}, {x + w, y + h}, {0.0f, 0.0f}, {static_cast<f32>(img.width), static_cast<f32>(img.height)},
         tint, layer, blend);
}

void draw_sprite(RenderFrameOutput& frame, const RenderImage& sprite, Vec2 feet, f32 height, f32 ratio,
                 bool facing_left, u32 layer) {
    if (!sprite.width || !sprite.height || height <= 0.0f) return;
    const f32 safe_ratio = std::max(ratio, 0.25f);
    const f32 width = height / safe_ratio * static_cast<f32>(sprite.width) / static_cast<f32>(sprite.height);
    const u32 tex = bind_art(frame, sprite);
    const f32 u0 = facing_left ? static_cast<f32>(sprite.width) : 0.0f;
    const f32 u1 = facing_left ? 0.0f : static_cast<f32>(sprite.width);
    quad(frame, tex, {feet.x - width * 0.5f, feet.y - height}, {feet.x + width * 0.5f, feet.y}, {u0, 0.0f},
         {u1, static_cast<f32>(sprite.height)}, Vec4{1.0f}, layer);
}

void draw_cursor_art(RenderFrameOutput& frame, Span<const RenderImage> art, f32 ratio, f32 x, f32 y, f32 height,
                     u32 layer) {
    const auto index = std::to_underlying(UiArt::Cursor);
    if (index >= art.size()) return;
    const auto& cur = art[index];
    if (!cur.width || !cur.height) return;
    const f32 width = height / std::max(ratio, 0.25f) * static_cast<f32>(cur.width) / static_cast<f32>(cur.height);
    frame.images.push_back({x, y, width, height, cur.width, cur.height, {}, layer, cur.rgba});
}

void draw_portrait_art(RenderFrameOutput& frame, Span<const RenderImage> art, f32 ratio, u32 actor, f32 x, f32 y,
                       f32 height, u32 layer) {
    if (actor >= 7u || height <= 0.0f) return;
    const usize index = std::to_underlying(UiArt::Portraits) + actor;
    if (index >= art.size()) return;
    const auto& face = art[index];
    if (!face.width || !face.height) return;
    const f32 width = height / std::max(ratio, 0.25f) * static_cast<f32>(face.width) / static_cast<f32>(face.height);
    frame.images.push_back({x, y, width, height, face.width, face.height, {}, layer, face.rgba});
}

void draw_icon8_art(RenderFrameOutput& frame, Span<const RenderImage> art, f32 ratio, u32 icon_id, f32 x, f32 y,
                    f32 height, u32 layer) {
    if (icon_id >= 16u || height <= 0.0f) return;
    const usize index = std::to_underlying(UiArt::Icons8) + icon_id;
    if (index >= art.size()) return;
    const auto& icon = art[index];
    if (!icon.width || !icon.height) return;
    const f32 width = height / std::max(ratio, 0.25f) * static_cast<f32>(icon.width) / static_cast<f32>(icon.height);
    frame.images.push_back({x, y, width, height, icon.width, icon.height, {}, layer, icon.rgba});
}

void draw_gauge(RenderFrameOutput& frame, f32 x, f32 y, f32 width, f32 height, f32 fill_ratio, Vec4 fill_color,
                u32 layer) {
    if (width <= 0.0f || height <= 0.0f) return;
    const f32 clamped = std::clamp(fill_ratio, 0.0f, 1.0f);
    const f32 py = std::min(0.0022f, height * 0.22f);
    const f32 px = py * 0.6f;
    constexpr Vec4 outline{0.78f, 0.78f, 0.74f, 0.95f};
    constexpr Vec4 trough{0.05f, 0.06f, 0.09f, 0.94f};
    constexpr Vec4 inset_shadow{0.0f, 0.0f, 0.0f, 0.45f};
    rect(frame, x - px, y - py, width + 2.0f * px, height + 2.0f * py, outline, layer);
    rect(frame, x, y, width, height, trough, layer);
    rect(frame, x, y, width, py, inset_shadow, layer);
    const f32 fill_w = width * clamped;
    if (fill_w > 0.0f) {
        rect(frame, x, y, fill_w, height, fill_color, layer);
        rect(frame, x, y, fill_w, height * 0.30f, {0.32f, 0.32f, 0.32f, 0.40f}, layer, BlendMode::Additive);
        rect(frame, x, y + height * 0.75f, fill_w, height * 0.25f, {0.26f, 0.26f, 0.26f, 0.35f}, layer,
             BlendMode::Subtractive);
    }
}

void draw_menu_backdrop(RenderFrameOutput& frame, Span<const RenderImage> art, f32 ratio, u32 layer) {
    const u32 style = frame.window_style % 4u;
    const usize slot = std::to_underlying(UiArt::MenuBackdrop) + style;
    if (slot >= art.size() || art[slot].width == 0u || art[slot].height == 0u) {
        rect(frame, 0.0f, 0.0f, 1.0f, 1.0f, {0.10f, 0.09f, 0.08f, 0.96f}, layer);
        return;
    }
    const auto& strip = art[slot];
    const u32 texture = bind_art(frame, strip);
    const f32 safe_ratio = std::max(ratio, 0.25f);
    const f32 strip_w = static_cast<f32>(strip.width) / (static_cast<f32>(strip.height) * safe_ratio);
    const u32 cols = static_cast<u32>(std::ceil(1.0f / std::max(strip_w, 0.02f)));
    const f32 max_u = static_cast<f32>(strip.width) - 0.02f;
    const f32 max_v = static_cast<f32>(strip.height) - 0.02f;
    constexpr Vec4 tint{0.94f, 0.94f, 0.94f, 1.0f};
    for (u32 col = 0u; col < cols; ++col) {
        const f32 left = static_cast<f32>(col) * strip_w;
        const f32 span = std::min(strip_w, 1.0f - left);
        if (span <= 0.0f) break;
        const f32 du = max_u * (span / strip_w);
        quad(frame, texture, {left, 0.0f}, {left + span, 1.0f}, {0.01f, 0.01f}, {0.01f + du, 0.01f + max_v}, tint,
             layer);
    }
}

void draw_window_art(RenderFrameOutput& frame, Span<const RenderImage> art, f32 ratio, f32 x, f32 y, f32 width,
                     f32 height, u32 layer, bool ornate) {
    if (width <= 0.0f || height <= 0.0f) return;
    const f32 safe_ratio = std::max(ratio, 0.25f);
    const u32 style = std::min<u32>(frame.window_style, 4u);
    const Vec3 base = style_base_wash(style);
    const bool has_swatch = art.size() > std::to_underlying(UiArt::Window) &&
                            art[std::to_underlying(UiArt::Window)].width >= 16u &&
                            art[std::to_underlying(UiArt::Window)].height >= 16u;

    const f32 swatch_wash = ornate ? 0.48f : 0.38f;
    const f32 wash_alpha = has_swatch ? swatch_wash : 0.88f;
    quad(frame, 0u, {x, y}, {x + width, y + height}, {}, {}, {base.r, base.g, base.b, wash_alpha}, layer);

    if (has_swatch) {
        const auto& win = art[std::to_underlying(UiArt::Window)];
        const u32 active_style = (style + 1u) * 16u <= win.width ? style : 0u;
        const f32 u0 = static_cast<f32>(active_style * 16u);
        const u32 texture = bind_art(frame, win);
        const f32 tile_h = 16.0f / 240.0f;
        const f32 tile_w = tile_h / safe_ratio;
        const u32 rows = static_cast<u32>(std::ceil(height / tile_h));
        const u32 cols = static_cast<u32>(std::ceil(width / tile_w));
        const f32 swatch_alpha = ornate ? 0.92f : 0.72f;
        Vec4 swatch_tint{1.0f, 1.0f, 1.0f, swatch_alpha};
        if (ornate) {
            swatch_tint =
                style == 4u ? Vec4{1.15f, 1.05f, 1.85f, swatch_alpha} : Vec4{1.42f, 1.42f, 1.42f, swatch_alpha};
        } else if (style == 4u) {
            swatch_tint = {0.95f, 0.88f, 1.40f, swatch_alpha};
        }
        for (u32 row = 0u; row < rows; ++row) {
            const f32 ty = static_cast<f32>(row) * tile_h;
            const f32 sh = std::min(tile_h, height - ty);
            if (sh <= 0.0f) break;
            const f32 dv = 15.98f * (sh / tile_h);
            for (u32 col = 0u; col < cols; ++col) {
                const f32 tx = static_cast<f32>(col) * tile_w;
                const f32 sw = std::min(tile_w, width - tx);
                if (sw <= 0.0f) break;
                const f32 du = 15.98f * (sw / tile_w);
                quad(frame, texture, {x + tx, y + ty}, {x + tx + sw, y + ty + sh}, {u0 + 0.01f, 0.01f},
                     {u0 + 0.01f + du, 0.01f + dv}, swatch_tint, layer);
            }
        }
    }

    const f32 py = 0.0026f;
    const f32 px = py / safe_ratio;
    const Vec3 bevel = style_bevel_color(art, style);
    const Vec4 bevel_hi{bevel.r * 1.15f, bevel.g * 1.15f, bevel.b * 1.15f, 0.90f};
    const Vec4 bevel_lo{bevel.r * 1.10f, bevel.g * 1.10f, bevel.b * 1.10f, 0.88f};
    const f32 right = x + width;
    const f32 bottom = y + height;
    rect(frame, x, y, width, py, bevel_hi, layer, BlendMode::Additive);
    rect(frame, x, y + py, px, std::max(0.0f, height - py), bevel_hi, layer, BlendMode::Additive);
    rect(frame, x, bottom - py, width, py, bevel_lo, layer, BlendMode::Subtractive);
    rect(frame, right - px, y, px, std::max(0.0f, height - py), bevel_lo, layer, BlendMode::Subtractive);

    const u32 border = layer + 1u;
    const bool ornate_drawn = ornate && draw_ornate_frame(frame, art, safe_ratio, x, y, width, height, border);
    if (!ornate_drawn) {
        constexpr Vec4 inner{200.0f / 255.0f, 200.0f / 255.0f, 200.0f / 255.0f, 0.98f};
        constexpr Vec4 outer{140.0f / 255.0f, 140.0f / 255.0f, 140.0f / 255.0f, 0.95f};
        constexpr Vec4 drop{0.05f, 0.06f, 0.09f, 0.90f};
        rect(frame, x, y - 3.0f * py, width, py, drop, border);
        rect(frame, x, bottom + 2.0f * py, width, py, drop, border);
        rect(frame, x - 3.0f * px, y, px, height, drop, border);
        rect(frame, right + 2.0f * px, y, px, height, drop, border);
        rect(frame, x - px, y - 2.0f * py, width + 2.0f * px, py, outer, border);
        rect(frame, x - px, bottom + py, width + 2.0f * px, py, outer, border);
        rect(frame, x - 2.0f * px, y - py, px, height + 2.0f * py, outer, border);
        rect(frame, right + px, y - py, px, height + 2.0f * py, outer, border);
        rect(frame, x - px, y - py, width + 2.0f * px, py, inner, border);
        rect(frame, x - px, bottom, width + 2.0f * px, py, inner, border);
        rect(frame, x - px, y, px, height, inner, border);
        rect(frame, right, y, px, height, inner, border);
    }
}

void draw_panel_box(RenderFrameOutput& frame, Span<const RenderImage> art, f32 ratio, f32 x, f32 y, f32 width,
                    f32 height, u32 layer, bool emphasized) {
    if (width <= 0.0f || height <= 0.0f) return;
    const f32 safe_ratio = std::max(ratio, 0.25f);
    const u32 style = std::min<u32>(frame.window_style, 4u);
    const Vec3 base = style_base_wash(style);
    const f32 bg_alpha = emphasized ? 0.72f : 0.56f;
    quad(frame, 0u, {x, y}, {x + width, y + height}, {}, {}, {base.r * 0.8f, base.g * 0.8f, base.b * 0.8f, bg_alpha},
         layer);

    const f32 py = 1.0f / 240.0f;
    const f32 px = py / safe_ratio;
    const Vec3 bevel = style_bevel_color(art, style);
    const f32 boost = emphasized ? 1.45f : 1.05f;
    const Vec4 hi{bevel.r * boost, bevel.g * boost, bevel.b * boost, 0.82f};
    const Vec4 lo{bevel.r * 0.95f, bevel.g * 0.95f, bevel.b * 0.95f, 0.82f};
    const u32 border = layer + 1u;
    rect(frame, x, y, width, py, hi, border, BlendMode::Additive);
    rect(frame, x, y + py, px, std::max(0.0f, height - py), hi, border, BlendMode::Additive);
    rect(frame, x, y + height - py, width, py, lo, border, BlendMode::Subtractive);
    rect(frame, x + width - px, y, px, std::max(0.0f, height - py), lo, border, BlendMode::Subtractive);
}

void apply_menu_font(RenderFrameOutput& frame, Span<const RenderImage> art, u32 viewport_w, u32 viewport_h) {
    if (art.size() <= std::to_underlying(UiArt::Latin) || viewport_w == 0u || viewport_h == 0u) return;
    const auto& latin = art[std::to_underlying(UiArt::Latin)];
    if (!latin.width || !latin.height) return;
    u32 font = 0u;
    std::vector<u32> cells;
    std::erase_if(frame.labels, [&](const engine::sim::RenderLabel& line) {
        const Vec2 viewport{static_cast<f32>(viewport_w), static_cast<f32>(viewport_h)};
        const f32 requested = line.height * viewport.y;
        if (requested < 12.0f) return false;
        cells.clear();
        StrView text = line.text;
        while (!text.empty()) {
            const auto cell = next_cell(text);
            if (!cell) return false;
            cells.push_back(*cell);
        }
        const f32 pitch = std::round(requested * 8.0f / 12.0f);
        const Vec2 size = Vec2{pitch, std::round(requested)} / viewport;
        if (line.x + size.x * static_cast<f32>(cells.size()) > 0.99f) return false;
        const bool dark = std::max({line.rgba.r, line.rgba.g, line.rgba.b}) < 0.35f;
        const Vec4 ink = dark ? Vec4{0.75f, 0.75f, 0.75f, line.rgba.a} : line.rgba * Vec4{1.22f, 1.22f, 1.22f, 1.0f};

        if (font == 0u) font = bind_art(frame, latin);
        Vec2 pos = glm::round(Vec2{line.x, line.y} * viewport) / viewport;
        for (const u32 id : cells) {
            if (id != kBlankGlyph) {
                const u32 col_x = (id % 31u) * 8u;
                const u32 row_y = (id / 31u) * 12u + (dark ? 36u : 0u);
                const Vec2 texel{static_cast<f32>(col_x), static_cast<f32>(row_y)};
                quad(frame, font, pos, pos + size, texel, texel + Vec2{8.0f, 12.0f}, ink, line.layer);
            }
            pos.x += size.x;
        }
        return true;
    });
}

} // namespace bof3
