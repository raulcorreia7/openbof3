#include "canvas.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <utility>
#include <vector>

namespace bof3 {
namespace {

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

void draw_scaled_art(RenderFrameOutput& frame, Span<const RenderImage> art, usize index, f32 ratio, f32 x, f32 y,
                     f32 height, u32 layer) {
    if (index >= art.size()) return;
    const auto& img = art[index];
    if (!img.width || !img.height) return;
    const f32 width = height / std::max(ratio, 0.25f) * static_cast<f32>(img.width) / static_cast<f32>(img.height);
    frame.images.push_back({x, y, width, height, img.width, img.height, {}, layer, img.rgba});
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

void draw_tinted_art(RenderFrameOutput& frame, Span<const RenderImage> art, UIArt id, f32 x, f32 y, f32 w, f32 h,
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
    draw_scaled_art(frame, art, std::to_underlying(UIArt::Cursor), ratio, x, y, height, layer);
}

void draw_portrait_art(RenderFrameOutput& frame, Span<const RenderImage> art, f32 ratio, u32 actor, f32 x, f32 y,
                       f32 height, u32 layer) {
    if (actor >= 7u || height <= 0.0f) return;
    draw_scaled_art(frame, art, std::to_underlying(UIArt::Portraits) + actor, ratio, x, y, height, layer);
}

void draw_icon8_art(RenderFrameOutput& frame, Span<const RenderImage> art, f32 ratio, u32 icon_id, f32 x, f32 y,
                    f32 height, u32 layer) {
    if (icon_id >= 16u || height <= 0.0f) return;
    draw_scaled_art(frame, art, std::to_underlying(UIArt::Icons8) + icon_id, ratio, x, y, height, layer);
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

void apply_menu_font(RenderFrameOutput& frame, Span<const RenderImage> art, u32 viewport_w, u32 viewport_h) {
    if (art.size() <= std::to_underlying(UIArt::Latin) || viewport_w == 0u || viewport_h == 0u) return;
    const auto& latin = art[std::to_underlying(UIArt::Latin)];
    if (!latin.width || !latin.height) return;
    u32 font = 0u;
    std::vector<u32> cells;
    std::erase_if(frame.labels, [&](const sim::RenderLabel& line) {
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
        const bool dark = std::max({line.rgba.x, line.rgba.y, line.rgba.z}) < 0.35f;
        const Vec4 ink = dark ? Vec4{0.75f, 0.75f, 0.75f, line.rgba.w} : line.rgba * Vec4{1.22f, 1.22f, 1.22f, 1.0f};

        if (font == 0u) font = bind_art(frame, latin);
        Vec2 pos = math::round(Vec2{line.x, line.y} * viewport) / viewport;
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
