#include "canvas.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <utility>
#include <vector>

namespace bof3 {
namespace {

constexpr u32 kAtlasColumns = 31u;
constexpr u32 kBlankGlyphRow = 3u;
constexpr u32 kBlankGlyph = kBlankGlyphRow * kAtlasColumns;
constexpr usize kArrowGlyphCount = 4u;
constexpr u32 kArrowGlyphStart = 75u;
constexpr u32 kUpperGlyphStart = 17u;
constexpr u32 kLowerGlyphStart = 49u;
constexpr u32 kQuestionGlyph = 44u;
constexpr u32 kExclamationGlyph = 45u;
constexpr u32 kPlusGlyph = 91u;
constexpr u32 kTildeGlyph = 92u;
constexpr u32 kPunctuationGlyphStart = 10u;
constexpr f32 kMinAspectRatio = 0.25f;
constexpr u32 kPortraitCount = 7u;
constexpr u32 kIcon8Count = 16u;
constexpr f32 kGaugeMaxBorderY = 0.0022f;
constexpr f32 kGaugeBorderHeightRatio = 0.22f;
constexpr f32 kGaugeBorderAspect = 0.6f;
constexpr f32 kGaugeHighlightHeightRatio = 0.30f;
constexpr Vec4 kGaugeHighlightTint{0.32f, 0.32f, 0.32f, 0.40f};
constexpr f32 kGaugeShadeStartRatio = 0.75f;
constexpr f32 kGaugeShadeHeightRatio = 0.25f;
constexpr Vec4 kGaugeShadeTint{0.26f, 0.26f, 0.26f, 0.35f};
constexpr u32 kGlyphWidthPx = 8u;
constexpr u32 kGlyphHeightPx = 12u;
constexpr u32 kDarkGlyphRowOffsetPx = 36u;
constexpr f32 kMaxLabelRight = 0.99f;
constexpr f32 kDarkInkLumaThreshold = 0.35f;
constexpr f32 kDarkInkChannel = 0.75f;
constexpr Vec4 kBrightInkGain{1.22f, 1.22f, 1.22f, 1.0f};

Opt<u32> NextCell(StrView& text) {
    constexpr std::array<StrView, kArrowGlyphCount> kArrows{"↑", "↓", "←", "→"};
    for (usize i = 0; i < kArrows.size(); ++i) {
        if (!text.starts_with(kArrows[i])) continue;
        text.remove_prefix(kArrows[i].size());
        return kArrowGlyphStart + static_cast<u32>(i);
    }
    const char c = text.front();
    text.remove_prefix(1);
    if (c == ' ') return kBlankGlyph;
    if (c >= 'A' && c <= 'Z') return static_cast<u32>(c - 'A') + kUpperGlyphStart;
    if (c >= 'a' && c <= 'z') return static_cast<u32>(c - 'a') + kLowerGlyphStart;
    if (c >= '0' && c <= '9') return static_cast<u32>(c - '0');
    if (c == '?') return kQuestionGlyph;
    if (c == '!') return kExclamationGlyph;
    if (c == '+') return kPlusGlyph;
    if (c == '~') return kTildeGlyph;
    constexpr StrView kPunctuation = "(),-./=";
    const auto index = kPunctuation.find(c);
    if (index != StrView::npos) return static_cast<u32>(index) + kPunctuationGlyphStart;
    return std::nullopt;
}

void DrawScaledArt(RenderFrameOutput& frame, Span<const RenderImage> art, usize index, f32 ratio, f32 x, f32 y,
                   f32 height, u32 layer) {
    if (index >= art.size()) return;
    const auto& img = art[index];
    if (!img.width || !img.height) return;
    const f32 width =
        height / std::max(ratio, kMinAspectRatio) * static_cast<f32>(img.width) / static_cast<f32>(img.height);
    frame.images.push_back({x, y, width, height, img.width, img.height, {}, layer, img.rgba});
}

} // namespace

u32 BindArt(RenderFrameOutput& frame, const RenderImage& img) {
    frame.images.push_back({0.0f, 0.0f, 0.0f, 0.0f, img.width, img.height, {}, 0u, img.rgba});
    return static_cast<u32>(frame.images.size());
}

void Quad(RenderFrameOutput& frame, u32 texture, Vec2 a, Vec2 b, Vec2 start, Vec2 end, Vec4 color, u32 layer,
          BlendMode blend) {
    const Vec2 c{b.x, a.y};
    const Vec2 d{a.x, b.y};
    const Vec2 u{end.x, start.y};
    const Vec2 v{start.x, end.y};
    frame.triangles.push_back({a, c, d, color, layer, texture, start, u, v, blend});
    frame.triangles.push_back({c, b, d, color, layer, texture, u, end, v, blend});
}

void DrawTintedArt(RenderFrameOutput& frame, Span<const RenderImage> art, UIArt id, f32 x, f32 y, f32 w, f32 h,
                   Vec4 tint, u32 layer, BlendMode blend) {
    const usize index = std::to_underlying(id);
    if (index >= art.size() || w <= 0.0f || h <= 0.0f) return;
    const auto& img = art[index];
    if (!img.width || !img.height) return;
    const u32 tex = BindArt(frame, img);
    Quad(frame, tex, {x, y}, {x + w, y + h}, {0.0f, 0.0f}, {static_cast<f32>(img.width), static_cast<f32>(img.height)},
         tint, layer, blend);
}

void DrawSprite(RenderFrameOutput& frame, const RenderImage& sprite, Vec2 feet, f32 height, f32 ratio, bool facing_left,
                u32 layer) {
    if (!sprite.width || !sprite.height || height <= 0.0f) return;
    const f32 safe_ratio = std::max(ratio, kMinAspectRatio);
    const f32 width = height / safe_ratio * static_cast<f32>(sprite.width) / static_cast<f32>(sprite.height);
    const u32 tex = BindArt(frame, sprite);
    const f32 u0 = facing_left ? static_cast<f32>(sprite.width) : 0.0f;
    const f32 u1 = facing_left ? 0.0f : static_cast<f32>(sprite.width);
    Quad(frame, tex, {feet.x - width * 0.5f, feet.y - height}, {feet.x + width * 0.5f, feet.y}, {u0, 0.0f},
         {u1, static_cast<f32>(sprite.height)}, Vec4{1.0f}, layer);
}

void DrawCursorArt(RenderFrameOutput& frame, Span<const RenderImage> art, f32 ratio, f32 x, f32 y, f32 height,
                   u32 layer) {
    DrawScaledArt(frame, art, std::to_underlying(UIArt::Cursor), ratio, x, y, height, layer);
}

void DrawPortraitArt(RenderFrameOutput& frame, Span<const RenderImage> art, f32 ratio, u32 actor, f32 x, f32 y,
                     f32 height, u32 layer) {
    if (actor >= kPortraitCount || height <= 0.0f) return;
    DrawScaledArt(frame, art, std::to_underlying(UIArt::Portraits) + actor, ratio, x, y, height, layer);
}

void DrawIcon8Art(RenderFrameOutput& frame, Span<const RenderImage> art, f32 ratio, u32 icon_id, f32 x, f32 y,
                  f32 height, u32 layer) {
    if (icon_id >= kIcon8Count || height <= 0.0f) return;
    DrawScaledArt(frame, art, std::to_underlying(UIArt::Icons8) + icon_id, ratio, x, y, height, layer);
}

void DrawGauge(RenderFrameOutput& frame, f32 x, f32 y, f32 width, f32 height, f32 fill_ratio, Vec4 fill_color,
               u32 layer) {
    if (width <= 0.0f || height <= 0.0f) return;
    const f32 clamped = std::clamp(fill_ratio, 0.0f, 1.0f);
    const f32 py = std::min(kGaugeMaxBorderY, height * kGaugeBorderHeightRatio);
    const f32 px = py * kGaugeBorderAspect;
    constexpr Vec4 kOutline{0.78f, 0.78f, 0.74f, 0.95f};
    constexpr Vec4 kTrough{0.05f, 0.06f, 0.09f, 0.94f};
    constexpr Vec4 kInsetShadow{0.0f, 0.0f, 0.0f, 0.45f};
    Rect(frame, x - px, y - py, width + 2.0f * px, height + 2.0f * py, kOutline, layer);
    Rect(frame, x, y, width, height, kTrough, layer);
    Rect(frame, x, y, width, py, kInsetShadow, layer);
    const f32 fill_w = width * clamped;
    if (fill_w > 0.0f) {
        Rect(frame, x, y, fill_w, height, fill_color, layer);
        Rect(frame, x, y, fill_w, height * kGaugeHighlightHeightRatio, kGaugeHighlightTint, layer, BlendMode::Additive);
        Rect(frame, x, y + height * kGaugeShadeStartRatio, fill_w, height * kGaugeShadeHeightRatio, kGaugeShadeTint,
             layer, BlendMode::Subtractive);
    }
}

void ApplyMenuFont(RenderFrameOutput& frame, Span<const RenderImage> art, u32 viewport_w, u32 viewport_h) {
    if (art.size() <= std::to_underlying(UIArt::Latin) || viewport_w == 0u || viewport_h == 0u) return;
    const auto& latin = art[std::to_underlying(UIArt::Latin)];
    if (!latin.width || !latin.height) return;
    u32 font = 0u;
    std::vector<u32> cells;
    constexpr f32 kGlyphWidthF = static_cast<f32>(kGlyphWidthPx);
    constexpr f32 kGlyphHeightF = static_cast<f32>(kGlyphHeightPx);
    std::erase_if(frame.labels, [&](const sim::RenderLabel& line) {
        const Vec2 viewport{static_cast<f32>(viewport_w), static_cast<f32>(viewport_h)};
        const f32 requested = line.height * viewport.y;
        if (requested < kGlyphHeightF) return false;
        cells.clear();
        StrView text = line.text;
        while (!text.empty()) {
            const auto cell = NextCell(text);
            if (!cell) return false;
            cells.push_back(*cell);
        }
        const f32 pitch = std::round(requested * kGlyphWidthF / kGlyphHeightF);
        const Vec2 size = Vec2{pitch, std::round(requested)} / viewport;
        if (line.x + size.x * static_cast<f32>(cells.size()) > kMaxLabelRight) return false;
        const bool dark = std::max({line.rgba.x, line.rgba.y, line.rgba.z}) < kDarkInkLumaThreshold;
        const Vec4 ink =
            dark ? Vec4{kDarkInkChannel, kDarkInkChannel, kDarkInkChannel, line.rgba.w} : line.rgba * kBrightInkGain;

        if (font == 0u) font = BindArt(frame, latin);
        Vec2 pos = math::Round(Vec2{line.x, line.y} * viewport) / viewport;
        for (const u32 id : cells) {
            if (id != kBlankGlyph) {
                const u32 col_x = (id % kAtlasColumns) * kGlyphWidthPx;
                const u32 row_y = (id / kAtlasColumns) * kGlyphHeightPx + (dark ? kDarkGlyphRowOffsetPx : 0u);
                const Vec2 texel{static_cast<f32>(col_x), static_cast<f32>(row_y)};
                Quad(frame, font, pos, pos + size, texel, texel + Vec2{kGlyphWidthF, kGlyphHeightF}, ink, line.layer);
            }
            pos.x += size.x;
        }
        return true;
    });
}

} // namespace bof3
