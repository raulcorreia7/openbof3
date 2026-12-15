#include "ui_assets.hpp"

#include <bof3/content.hpp>
#include <bof3/minigames_presentation.hpp>

#include "draw.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <utility>
#include <vector>

namespace bof3 {
namespace {
using engine::sim::HostBridge;

f32 aspect(const HostBridge& host) {
    return static_cast<f32>(host.width) / static_cast<f32>(host.height);
}

void image(HostBridge& host, UiArt id, f32 x, f32 y, f32 height, u32 layer, usize offset = 0) {
    const usize index = std::to_underlying(id) + offset;
    if (index >= game_content(host).art.size()) return;
    const auto& art = game_content(host).art[index];
    if (!art.width || !art.height) return;
    const f32 width = height / aspect(host) * static_cast<f32>(art.width) / static_cast<f32>(art.height);
    host.frame.images.push_back({x, y, width, height, art.width, art.height, {}, layer, art.rgba});
}

void prop(HostBridge& host, UiArt id, f32 x, f32 y, f32 height, u32 layer) {
    if (game_content(host).art.size() <= std::to_underlying(id)) return;
    const auto& art = game_content(host).art[std::to_underlying(id)];
    if (!art.height) return;
    const f32 width = height / aspect(host) * static_cast<f32>(art.width) / static_cast<f32>(art.height);
    image(host, id, x - width * .5f, y - height, height, layer);
}

u32 material(HostBridge& host, UiArt id) {
    const auto& art = game_content(host).art.at(std::to_underlying(id));
    host.frame.images.push_back({0, 0, 0, 0, art.width, art.height, {}, 0, art.rgba});
    return static_cast<u32>(host.frame.images.size());
}

void quad(RenderFrameOutput& frame, u32 texture, Vec2 a, Vec2 b, Vec2 start, Vec2 end, Vec4 color, u32 layer,
          engine::sim::BlendMode blend = engine::sim::BlendMode::Alpha) {
    const Vec2 c{b.x, a.y};
    const Vec2 d{a.x, b.y};
    const Vec2 u{end.x, start.y};
    const Vec2 v{start.x, end.y};
    frame.triangles.push_back({a, c, d, color, layer, texture, start, u, v, blend});
    frame.triangles.push_back({c, b, d, color, layer, texture, u, end, v, blend});
}

void push_quad(RenderFrameOutput& frame, f32 x, f32 y, f32 w, f32 h, Vec4 color, u32 layer,
               engine::sim::BlendMode blend = engine::sim::BlendMode::Alpha) {
    if (w <= 0.0f || h <= 0.0f) return;
    frame.quads.push_back({x, y, w, h, color, 0.0f, layer, blend});
}

u32 bind_art(RenderFrameOutput& frame, const RenderImage& img) {
    frame.images.push_back({0, 0, 0, 0, img.width, img.height, {}, 0, img.rgba});
    return static_cast<u32>(frame.images.size());
}

void draw_tinted_art(RenderFrameOutput& frame, Span<const RenderImage> art, UiArt id, f32 x, f32 y, f32 w, f32 h,
                     Vec4 tint, u32 layer, engine::sim::BlendMode blend = engine::sim::BlendMode::Alpha) {
    const usize index = std::to_underlying(id);
    if (index >= art.size() || w <= 0.0f || h <= 0.0f) return;
    const auto& img = art[index];
    if (!img.width || !img.height) return;
    const u32 tex = bind_art(frame, img);
    quad(frame, tex, {x, y}, {x + w, y + h}, {0.0f, 0.0f}, {static_cast<f32>(img.width), static_cast<f32>(img.height)},
         tint, layer, blend);
}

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

// Retail Menu_DrawWindowFrame 9-slice gilded parchment outer surround around the window interior.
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

// The 8 by 12 character cells occupy three rows of 31 glyphs in the US system texture.
constexpr u32 blank = 3 * 31;

Opt<u32> next_cell(StrView& text) {
    constexpr std::array<StrView, 4> arrows{"↑", "↓", "←", "→"};
    for (usize i = 0; i < arrows.size(); ++i) {
        if (!text.starts_with(arrows[i])) continue;
        text.remove_prefix(arrows[i].size());
        return 75 + static_cast<u32>(i);
    }
    const char c = text.front();
    text.remove_prefix(1);
    if (c == ' ') return blank;
    if (c >= 'A' && c <= 'Z') return static_cast<u32>(c - 'A') + 17;
    if (c >= 'a' && c <= 'z') return static_cast<u32>(c - 'a') + 49;
    if (c >= '0' && c <= '9') return static_cast<u32>(c - '0');
    if (c == '?') return 44;
    if (c == '!') return 45;
    if (c == '+') return 91;
    if (c == '~') return 92;
    constexpr StrView punctuation = "(),-./=";
    const auto index = punctuation.find(c);
    if (index != StrView::npos) return static_cast<u32>(index) + 10;
    return std::nullopt;
}

} // namespace

void draw_chrysm(HostBridge& host, f32 x, f32 y, f32 height, u32 layer) {
    prop(host, UiArt::Chrysm, x, y, height, layer);
}

void draw_cage(HostBridge& host, f32 x, f32 y, f32 height, u32 layer) {
    prop(host, UiArt::Cage, x, y, height, layer);
}

void draw_car(HostBridge& host, f32 x, f32 y, f32 height, u32 layer) {
    prop(host, UiArt::Car, x, y, height, layer);
}

void apply_menu_font(HostBridge& host) {
    if (game_content(host).art.size() <= std::to_underlying(UiArt::Latin)) return;
    u32 font = 0;
    std::vector<u32> cells;
    std::erase_if(host.frame.labels, [&](const engine::sim::RenderLabel& line) {
        const Vec2 viewport{host.width, host.height};
        const f32 requested = line.height * viewport.y;
        // Keep the entire run in the text shaper if any character needs fallback.
        if (requested < 12) return false;
        cells.clear();
        StrView text = line.text;
        while (!text.empty()) {
            const auto cell = next_cell(text);
            if (!cell) return false;
            cells.push_back(*cell);
        }
        // Snap the glyph pitch and origin to whole pixels so repeated strokes stay the same width.
        const f32 pitch = std::round(requested * 8 / 12);
        const Vec2 size = Vec2{pitch, std::round(requested)} / viewport;
        if (line.x + size.x * static_cast<f32>(cells.size()) > .99f) return false;
        const bool dark = std::max({line.rgba.r, line.rgba.g, line.rgba.b}) < .35f;
        const Vec4 ink = dark ? Vec4{.75f, .75f, .75f, line.rgba.a} : line.rgba * Vec4{1.22f, 1.22f, 1.22f, 1};

        if (font == 0) font = material(host, UiArt::Latin);
        Vec2 pos = glm::round(Vec2{line.x, line.y} * viewport) / viewport;
        for (u32 id : cells) {
            if (id != blank) {
                const Vec2 texel{(id % 31) * 8, (id / 31) * 12 + (dark ? 36 : 0)};
                quad(host.frame, font, pos, pos + size, texel, texel + Vec2{8, 12}, ink, line.layer);
            }
            pos.x += size.x;
        }
        return true;
    });
}

// Authentic 1997 PS1 BOF3 window chrome: optional gilded 9-slice Menu_DrawWindowFrame surround,
// tiled 16x16 retail stone swatch modulated at PS1 0xAC/0x80 luminance, UI_WindowDrawFrame 3D
// additive/subtractive bevels from StyleColors, and chamfered UI_WindowDrawPanelBox outlines.
void draw_window_art(RenderFrameOutput& frame, Span<const RenderImage> art, f32 ratio, f32 x, f32 y, f32 width,
                     f32 height, u32 layer, bool ornate) {
    if (width <= 0.0f || height <= 0.0f) return;
    const f32 safe_ratio = std::max(ratio, 0.25f);
    const u32 style = std::min<u32>(frame.window_style, 4u);
    const Vec3 base = style_base_wash(style);
    const bool has_swatch = art.size() > std::to_underlying(UiArt::Window) &&
                            art[std::to_underlying(UiArt::Window)].width >= 16u &&
                            art[std::to_underlying(UiArt::Window)].height >= 16u;

    // Emit the under-wash as untextured triangles before the tiled swatch so it stays strictly behind
    // the stone texture on the same layer.
    const f32 swatch_wash = ornate ? 0.48f : 0.38f;
    const f32 wash_alpha = has_swatch ? swatch_wash : 0.88f;
    const Vec4 wash{base.r, base.g, base.b, wash_alpha};
    quad(frame, 0u, {x, y}, {x + width, y + height}, {}, {}, wash, layer);

    if (has_swatch) {
        const auto& win = art[std::to_underlying(UiArt::Window)];
        const u32 active_style = (style + 1u) * 16u <= win.width ? style : 0u;
        const f32 u0 = static_cast<f32>(active_style * 16u);
        const u32 texture = bind_art(frame, win);
        // Native 16x16 swatch on a 240-line screen spans 1/15 of viewport height.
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

    // Retail UI_WindowDrawFrame 3D inner bevel: additive light catch on top/left, subtractive depth
    // on bottom/right using the active style's color from 0x80033a00.
    const f32 py = 0.0026f;
    const f32 px = py / safe_ratio;
    const Vec3 bevel = style_bevel_color(art, style);
    const Vec4 bevel_hi{bevel.r * 1.15f, bevel.g * 1.15f, bevel.b * 1.15f, 0.90f};
    const Vec4 bevel_lo{bevel.r * 1.10f, bevel.g * 1.10f, bevel.b * 1.10f, 0.88f};
    const f32 right = x + width;
    const f32 bottom = y + height;
    push_quad(frame, x, y, width, py, bevel_hi, layer, engine::sim::BlendMode::Additive);
    push_quad(frame, x, y + py, px, std::max(0.0f, height - py), bevel_hi, layer, engine::sim::BlendMode::Additive);
    push_quad(frame, x, bottom - py, width, py, bevel_lo, layer, engine::sim::BlendMode::Subtractive);
    push_quad(frame, right - px, y, px, std::max(0.0f, height - py), bevel_lo, layer,
              engine::sim::BlendMode::Subtractive);

    const u32 border = layer + 1u;
    const bool ornate_drawn = ornate && draw_ornate_frame(frame, art, safe_ratio, x, y, width, height, border);
    if (!ornate_drawn) {
        constexpr Vec4 inner{200.0f / 255.0f, 200.0f / 255.0f, 200.0f / 255.0f, 0.98f};
        constexpr Vec4 outer{140.0f / 255.0f, 140.0f / 255.0f, 140.0f / 255.0f, 0.95f};
        constexpr Vec4 drop{0.05f, 0.06f, 0.09f, 0.90f};
        // Chamfered outer dark hairline.
        rect(frame, x, y - 3.0f * py, width, py, drop, border);
        rect(frame, x, bottom + 2.0f * py, width, py, drop, border);
        rect(frame, x - 3.0f * px, y, px, height, drop, border);
        rect(frame, right + 2.0f * px, y, px, height, drop, border);
        // Chamfered outer bevel (140, 140, 140).
        rect(frame, x, y - 2.0f * py, width, py, outer, border);
        rect(frame, x, bottom + py, width, py, outer, border);
        rect(frame, x - 2.0f * px, y, px, height, outer, border);
        rect(frame, right + px, y, px, height, outer, border);
        // Crisp inner perimeter (200, 200, 200).
        rect(frame, x - px, y - py, width + 2.0f * px, py, inner, border);
        rect(frame, x - px, bottom, width + 2.0f * px, py, inner, border);
        rect(frame, x - px, y, px, height, inner, border);
        rect(frame, right, y, px, height, inner, border);
    }
}

// Translucent battle HUD panel with subtle style-tinted 1px additive/subtractive hairlines.
void draw_battle_panel(RenderFrameOutput& frame, Span<const RenderImage> art, f32 ratio, f32 x, f32 y, f32 width,
                       f32 height, u32 layer, bool emphasized) {
    if (width <= 0.0f || height <= 0.0f) return;
    const f32 safe_ratio = std::max(ratio, 0.25f);
    const u32 style = std::min<u32>(frame.window_style, 4u);
    const Vec3 base = style_base_wash(style);
    const f32 alpha = emphasized ? 0.68f : 0.42f;
    push_quad(frame, x, y, width, height, {base.r, base.g, base.b, alpha}, layer);

    const f32 py = 1.0f / 240.0f;
    const f32 px = py / safe_ratio;
    const Vec3 bevel = style_bevel_color(art, style);
    const f32 edge_alpha = emphasized ? 0.85f : 0.65f;
    const Vec4 hi{bevel.r * 1.15f, bevel.g * 1.15f, bevel.b * 1.15f, edge_alpha};
    const Vec4 lo{bevel.r * 1.10f, bevel.g * 1.10f, bevel.b * 1.10f, edge_alpha};
    const u32 border = layer + 1u;
    push_quad(frame, x, y, width, py, hi, border, engine::sim::BlendMode::Additive);
    push_quad(frame, x, y + py, px, std::max(0.0f, height - py), hi, border, engine::sim::BlendMode::Additive);
    push_quad(frame, x, y + height - py, width, py, lo, border, engine::sim::BlendMode::Subtractive);
    push_quad(frame, x + width - px, y, px, std::max(0.0f, height - py), lo, border,
              engine::sim::BlendMode::Subtractive);
}

void draw_window(HostBridge& host, f32 x, f32 y, f32 width, f32 height, bool ornate) {
    draw_window_art(host.frame, game_content(host).art, aspect(host), x, y, width, height, 10, ornate);
}

// Retail Menu_DrawClutStrip tapestry tiled horizontally across the viewport at native aspect ratio.
void draw_menu_backdrop(HostBridge& host, u32 layer) {
    const auto& art = game_content(host).art;
    const u32 style = host.frame.window_style % 4u;
    const usize slot = std::to_underlying(UiArt::MenuBackdrop) + style;
    if (slot >= art.size() || art[slot].width == 0u || art[slot].height == 0u) {
        rect(host.frame, 0.0f, 0.0f, 1.0f, 1.0f, {0.10f, 0.09f, 0.08f, 0.96f}, layer);
        return;
    }
    const auto& strip = art[slot];
    const u32 texture = bind_art(host.frame, strip);
    const f32 safe_ratio = std::max(aspect(host), 0.25f);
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
        quad(host.frame, texture, {left, 0.0f}, {left + span, 1.0f}, {0.01f, 0.01f}, {0.01f + du, 0.01f + max_v}, tint,
             layer);
    }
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
    push_quad(frame, x - px, y - py, width + 2.0f * px, height + 2.0f * py, outline, layer);
    push_quad(frame, x, y, width, height, trough, layer);
    push_quad(frame, x, y, width, py, inset_shadow, layer);
    const f32 fill_w = width * clamped;
    if (fill_w > 0.0f) {
        push_quad(frame, x, y, fill_w, height, fill_color, layer);
        push_quad(frame, x, y, fill_w, height * 0.30f, {0.32f, 0.32f, 0.32f, 0.40f}, layer,
                  engine::sim::BlendMode::Additive);
        push_quad(frame, x, y + height * 0.75f, fill_w, height * 0.25f, {0.26f, 0.26f, 0.26f, 0.35f}, layer,
                  engine::sim::BlendMode::Subtractive);
    }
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

void draw_title_art(HostBridge& host) {
    const auto ratio = aspect(host);
    const bool stacked = ratio < 1.24f;
    host.frame.clear_color = {0, 0, 0, 1};
    const f32 mural_height = std::max(.93f, ratio * 192 / 1024);
    image(host, UiArt::Mural, (1 - mural_height * 1024 / (192 * ratio)) * .5f, (1 - mural_height) * .5f, mural_height,
          0);

    const f32 height = stacked ? std::min(.285f, .45f * ratio) : std::min(.54f, .296f * ratio);
    const f32 center = stacked ? .5f : .5f + std::min(.17f, .31f / ratio);
    const f32 y = (stacked ? .17f : .46f) - height / 2;
    image(host, UiArt::Numeral, center - .9f * height / ratio, y, height, 1);
    image(host, UiArt::Wordmark, center - height / ratio, y + height * .08f, height * .8f, 2);
    const auto credits_height = std::min(.083f, .195f * ratio);
    image(host, UiArt::Copyright, center - credits_height * 82 / (48 * ratio), stacked ? .897f : .843f, credits_height,
          3);
}

void draw_title_menu(HostBridge& host, usize cursor, StrView start_label, StrView continue_label,
                     StrView options_label) {
    const auto ratio = aspect(host);
    const bool stacked = ratio < 1.24f;
    const f32 scale = stacked ? std::min(1.0f, ratio * 1.55f) : std::min(1.0f, ratio / 1.66f);
    const f32 dx = scale / ratio;
    const f32 width = .54f * dx;
    const f32 x = stacked ? .5f - width / 2 : .5f - .776f * dx;
    const f32 y = stacked ? .335f : .215f;
    const f32 step = stacked ? .073f : .081f;
    const StrView row_continue = continue_label.empty() ? StrView{"Load Diary"} : continue_label;
    const StrView row_options = options_label.empty() ? StrView{"Settings"} : options_label;
    const auto rows =
        std::to_array<StrView>({start_label, row_continue, row_options, "Mods", "Developer Test Area", "Quit"});
    draw_window(host, x, y, width, step * static_cast<f32>(rows.size()) + .052f);
    for (usize i = 0; i < rows.size(); ++i) {
        const f32 middle = y + .026f + (static_cast<f32>(i) + .5f) * step;
        if (cursor == i) {
            draw_cursor(host, x + .032f * dx, middle - .018f * scale, .036f * scale);
        }
        const f32 left = x + .117f * dx;
        if (i < 2 && start_label == "New Game") {
            image(host, i == 0 ? UiArt::NewGame : UiArt::LoadGame, left, middle - .022f * scale, .044f * scale, 15);
            continue;
        }
        const Vec4 ink = cursor == i ? Vec4{1, .8f, .42f, 1} : Vec4{1, .965f, .86f, 1};
        label(host.frame, left, middle - .015f * scale, .030f * scale, rows[i], ink);
    }
    label(host.frame, x + .05f * dx, y + step * 6 + .075f, .024f * scale, "↑ ↓  Browse    Enter  Select",
          {1, .965f, .86f, 1});
}

// Retail title sequence phases (0=Mural scroll, 1=Logo+Press Start, 2=New/Load choices, 3=Launcher).
void draw_title_screen(HostBridge& host, u8 phase, f32 timer_sec, usize cursor, bool has_save, StrView start_label,
                       StrView continue_label, StrView options_label) {
    host.frame.clear_color = {0.0f, 0.0f, 0.0f, 1.0f};
    const auto& art = game_content(host).art;
    if (art.empty()) {
        if (phase == 3u) draw_title_menu(host, cursor, start_label, continue_label, options_label);
        return;
    }
    if (phase == 3u) {
        draw_title_art(host);
        draw_title_menu(host, cursor, start_label, continue_label, options_label);
        return;
    }

    const auto c = make_psx_canvas(aspect(host));
    if (phase == 0u) {
        const f32 scroll = timer_sec * 60.0f;
        const f32 fade_in = std::clamp(timer_sec / 1.2f, 0.0f, 1.0f);
        const f32 fade_out = std::clamp((20.0f - timer_sec) / 1.5f, 0.0f, 1.0f);
        const f32 a = std::min(fade_in, fade_out);
        draw_tinted_art(host.frame, art, UiArt::Mural, c.x(320.0f - scroll), c.y(24.0f), c.w(1024.0f), c.h(192.0f),
                        {a, a, a, 1.0f}, 0u);
        return;
    }
    if (phase == 1u) {
        const f32 a = std::clamp(0.25f + timer_sec * 1.5f, 0.0f, 1.0f);
        const Vec4 tint{a, a, a, 1.0f};
        draw_tinted_art(host.frame, art, UiArt::Numeral, c.x(26.0f), c.y(24.0f), c.w(288.0f), c.h(160.0f), tint, 1u);
        draw_tinted_art(host.frame, art, UiArt::Wordmark, c.x(-6.0f), c.y(28.0f), c.w(320.0f), c.h(128.0f), tint, 2u);
        draw_tinted_art(host.frame, art, UiArt::Trademark, c.x(262.0f), c.y(130.0f), c.w(12.0f), c.h(10.0f), tint, 3u);
        draw_tinted_art(host.frame, art, UiArt::Copyright, c.x(12.0f), c.y(200.0f), c.w(160.0f), c.h(16.0f), tint, 3u);
        draw_tinted_art(host.frame, art, UiArt::CopyrightLine2, c.x(12.0f), c.y(212.0f), c.w(304.0f), c.h(16.0f), tint,
                        3u);
        const f32 pulse = 0.28f + 0.72f * (1.0f - std::abs(std::fmod(std::max(timer_sec, 0.0f) * 1.4f, 2.0f) - 1.0f));
        draw_tinted_art(host.frame, art, UiArt::PressStart, c.x(48.0f), c.y(184.0f), c.w(224.0f), c.h(16.0f),
                        {pulse * a, pulse * a, pulse * a, 1.0f}, 3u);
        return;
    }
    if (phase == 2u) {
        constexpr Vec4 dim{0.42f, 0.42f, 0.42f, 1.0f};
        draw_tinted_art(host.frame, art, UiArt::Numeral, c.x(26.0f), c.y(24.0f), c.w(288.0f), c.h(160.0f), dim, 1u);
        draw_tinted_art(host.frame, art, UiArt::Wordmark, c.x(-6.0f), c.y(28.0f), c.w(320.0f), c.h(128.0f), dim, 2u);
        if (has_save) {
            const f32 ng = cursor == 0u ? 1.0f : 0.45f;
            const f32 lg = cursor == 1u ? 1.0f : 0.45f;
            draw_tinted_art(host.frame, art, UiArt::NewGame, c.x(96.0f), c.y(80.0f), c.w(128.0f), c.h(16.0f),
                            {ng, ng, ng, 1.0f}, 15u);
            draw_tinted_art(host.frame, art, UiArt::LoadGame, c.x(92.0f), c.y(112.0f), c.w(144.0f), c.h(16.0f),
                            {lg, lg, lg, 1.0f}, 15u);
        } else {
            draw_tinted_art(host.frame, art, UiArt::NewGame, c.x(96.0f), c.y(96.0f), c.w(128.0f), c.h(16.0f),
                            {1.0f, 1.0f, 1.0f, 1.0f}, 15u);
        }
    }
}

void draw_shisu(HostBridge& host, u32 stage, f32 x, f32 y, f32 height, u32 layer) {
    image(host, UiArt::Shisu, x, y, height, layer, stage % 3u);
}

void draw_portrait(HostBridge& host, u32 actor, f32 x, f32 y, f32 height, u32 layer) {
    draw_portrait_art(host.frame, game_content(host).art, aspect(host), actor, x, y, height, layer);
}

void draw_cursor_art(RenderFrameOutput& frame, Span<const RenderImage> art, f32 ratio, f32 x, f32 y, f32 height,
                     u32 layer) {
    const auto index = std::to_underlying(UiArt::Cursor);
    if (index >= art.size()) return;
    const auto& cur = art[index];
    if (!cur.width || !cur.height) return;
    const f32 width = height / ratio * static_cast<f32>(cur.width) / static_cast<f32>(cur.height);
    frame.images.push_back({x, y, width, height, cur.width, cur.height, {}, layer, cur.rgba});
}

void draw_cursor(HostBridge& host, f32 x, f32 y, f32 height, u32 layer) {
    image(host, UiArt::Cursor, x, y, height, layer);
}

void scenery(HostBridge& host, MapSection map, Vec2 origin, Vec2 size, u32 layer) {
    if (!map.columns || !map.rows) return;
    const auto& areas = game_content(host).areas;
    const auto it = std::ranges::find(areas, map.area, &FieldMap::area_id);
    if (it == areas.end() || it->atlas.empty() || it->atlas_width < 16 || it->width < usize{map.left} + map.columns ||
        it->height < usize{map.top} + map.rows || it->grid.size() < usize{it->width} * it->height)
        return;
    host.frame.images.push_back({0, 0, 0, 0, it->atlas_width, it->atlas_height, {}, 0, it->atlas});
    const auto texture = static_cast<u32>(host.frame.images.size());
    const Vec4 tint{map.brightness, map.brightness, map.brightness, 1};
    const Vec2 tile = size / Vec2{map.columns, map.rows};
    const u32 stride = it->atlas_width / 16;
    for (u32 j = 0; j < map.rows; ++j) {
        for (u32 i = 0; i < map.columns; ++i) {
            const u32 index = it->grid[usize{j + map.top} * it->width + map.left + i];
            const Vec2 texel{index % stride * 16, index / stride * 16};
            const Vec2 pos = origin + tile * Vec2{i, j};
            quad(host.frame, texture, pos, pos + tile, texel + Vec2{.01f}, texel + Vec2{15.99f}, tint, layer);
        }
    }
}

void draw_activity_background(HostBridge& host, StrView family, u32 index, f32 x, f32 y, f32 w, f32 h) {
    if (h <= 0 || w <= 0 || host.width == 0 || host.height == 0) return;
    if (family == "fishing") {
        // The base grid in AREA030 stores unusually dim light levels for the water.
        scenery(host, {"area030", 4, 17, 15, 3, 4.25f}, {x, y}, {w, h});
        // Actor 71's casting and resting poses have different bounds. Anchor the cropped frames at the feet.
        constexpr auto offsets =
            std::to_array<Vec2>({{35, 40}, {12, 40}, {10, 40}, {10, 40}, {10, 44}, {10, 45}, {9, 44}});
        const auto pose = std::min(index, static_cast<u32>(offsets.size() - 1));
        const auto unit = std::min(h / 50, w * aspect(host) * .12f / 35);
        const auto height = unit * offsets[pose].y;
        image(host, UiArt::Angler, x + .13f * w - offsets[pose].x * unit / aspect(host), y + .94f * h - height, height,
              13, pose);
    } else if (family == "village") {
        scenery(host, {"area175", 24, 5, 39, 11}, {x, y}, {w, h});
    } else if (family == "well") {
        // The well spans tiles [46, 48) by [26, 28). Keep the character beside its west rim.
        const auto ratio = w * aspect(host) / h;
        const u32 rows = ratio > 9 ? 3 : 5;
        const auto side = static_cast<u32>(std::clamp(std::round(ratio * static_cast<f32>(rows) / 2), 4.0f, 17.0f));
        scenery(host, {"area068", 46 - side, 26 - rows / 2, 2 * side, rows}, {x, y}, {w, h});
        const u32 pose = std::min(index, 4u);
        const auto slot = std::to_underlying(UiArt::Well) + pose;
        const auto& art = game_content(host).art;
        if (slot >= art.size()) return;
        const f32 unit = std::min(h / 72, .45f * w * aspect(host) / 48);
        const f32 left = x + w * .5f - unit * static_cast<f32>(art[slot].width) / aspect(host);
        const f32 height = static_cast<f32>(art[slot].height) * unit;
        image(host, UiArt::Well, left, y + .84f * h - height, height, 13, pose);
    } else if (family == "desert") {
        if (game_content(host).art.size() < std::to_underlying(UiArt::Count)) return;
        const auto sky = material(host, UiArt::Night);
        const f32 horizon = y + .73f * h;
        const f32 strip = .73f * h * 256 / (88 * aspect(host));
        const auto repeats = static_cast<u32>(std::ceil(w / strip));
        for (u32 i = 0; i < repeats; ++i) {
            const f32 left = static_cast<f32>(i) * strip;
            const f32 span = std::min(strip, w - left);
            quad(host.frame, sky, {x + left, y}, {x + left + span, horizon}, {0, 0}, {256 * span / strip, 88},
                 {2, 2, 2, 1}, 12);
        }
        scenery(host, {"area189", 38, 39, 46, 3, .42f}, {x, horizon}, {w, .27f * h});
        const auto ridge = std::min(.34f * h, .09f * w * aspect(host));
        image(host, UiArt::Dunes, x + .59f * w, horizon - .95f * ridge, ridge, 13);
        const auto height = .68f * h;
        image(host, UiArt::Traveler, x + .5f * w - height * .36f / aspect(host), y + .26f * h, height, 14, index % 6);
    } else if (family == "shisu") {
        scenery(host, {"area130", 2, 126, 14, 4}, {x, y}, {w, h});
        image(host, UiArt::Chef, x + .22f * w, y + .08f * h, h * .84f, 13);
        image(host, UiArt::Shisu, x + .55f * w, y + .42f * h, h * .45f, 13, index % 3);
    }
}

void draw_command(RenderFrameOutput& frame, Span<RenderImage> art, f32 ratio, u32 command, bool selected, f32 x, f32 y,
                  f32 height) {
    if (command >= 7) return;
    const auto index = std::to_underlying(UiArt::Commands) + command + (selected ? 7u : 0u);
    if (index >= art.size()) return;
    const auto& icon = art[index];
    frame.images.push_back({x, y, height / ratio, height, icon.width, icon.height, {}, 15, icon.rgba});
}

void draw_card(HostBridge& host, u32 value, f32 x, f32 y, f32 height) {
    if (value > 9) return;
    const auto h = std::min(height, .10f * aspect(host));
    image(host, UiArt::Cards, x, y + .5f * (height - h), h, 15, value);
}

void draw_job(HostBridge& host, FairyJob job, f32 x, f32 y, f32 height) {
    if (job == FairyJob::Idle || job > FairyJob::Gift) return;
    // Hunt, Clear, Build followed by the ten badges in COMMU01 menu order.
    constexpr std::array<u8, 13> jobs{0, 1, 2, 4, 5, 12, 8, 10, 11, 3, 9, 7, 6};
    image(host, UiArt::Jobs, x, y, height, 15, jobs[std::to_underlying(job) - 1]);
}

void draw_catch(HostBridge& host, u32 fish, u32 frame, f32 x, f32 y, f32 height) {
    if (fish >= 56) fish -= 56;
    if (fish >= 23) return;
    if (frame == 0)
        image(host, UiArt::FishCards, x, y, height, 15, fish);
    else
        image(host, UiArt::Fish, x, y, height, 15, fish * 4 + (frame - 1) % 4);
}

void draw_fairy(HostBridge& host, u32 color, u32 frame, f32 x, f32 y, f32 height) {
    image(host, UiArt::Fairies, x, y, height, 15, color % 7 * 6 + frame % 6);
}

void draw_lure(HostBridge& host, u32 id, u32 frame, f32 x, f32 y, f32 height) {
    if (id >= 28) id -= 28;
    if (id >= 18) return;
    image(host, UiArt::Lures, x, y, height, 15, id * 4 + frame % 4);
}

} // namespace bof3
