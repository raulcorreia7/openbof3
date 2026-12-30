#include <bof3/render/ui/bitmap_font.hpp>
#include <engine/core/memory/small_vector.hpp>

#include <algorithm>
#include <cmath>
#include <utility>
#include <vector>

namespace bof3::ui {
namespace {

constexpr u32 kBlankGlyphCell = kFontAtlasRows * kFontAtlasColumns;
constexpr usize kArrowCount = 4u;
constexpr u32 kArrowGlyphStart = 75u;
constexpr u32 kUpperGlyphStart = 17u;
constexpr u32 kLowerGlyphStart = 49u;
constexpr u32 kLowerGCell = kLowerGlyphStart + 6u;
constexpr f32 kLowerGDescenderShiftTexels = 1.5f;
constexpr u32 kQuestionGlyph = 44u;
constexpr u32 kExclamationGlyph = 45u;
constexpr u32 kPlusGlyph = 91u;
constexpr u32 kTildeGlyph = 92u;
constexpr u32 kPunctuationGlyphStart = 10u;
constexpr usize kRgbaStride = 4u;
constexpr u8 kAlphaThreshold = 16u;
constexpr u8 kMinGlyphWidthPx = 2u;
constexpr u8 kDefaultNarrowAdvance = 4u;
constexpr u8 kDefaultMediumAdvance = 6u;
constexpr u8 kDefaultWideAdvance = 8u;
constexpr f32 kMaxLabelRight = 0.995f;
constexpr f32 kDarkInkLumaThreshold = 0.35f;
constexpr f32 kDarkInkChannel = 0.75f;
constexpr Vec4 kBrightInkGain{1.22f, 1.22f, 1.22f, 1.0f};
constexpr f32 kTightKernPx = -1.0f;
constexpr u32 kPeriodPunctOffset = 4u;
constexpr u32 kLetterIOffset = 8u;
constexpr u32 kLetterLOffset = 11u;
constexpr u32 kLetterMOffset = 12u;
constexpr u32 kLetterWOffset = 22u;
constexpr usize kAlphaByteOffset = 3u;

struct KernPair {
    char first;
    char second;
    f32 delta_px;
};

constexpr std::array<KernPair, 14> kRetailKerningPairs{{
    {'A', 'V', kTightKernPx},
    {'A', 'W', kTightKernPx},
    {'A', 'Y', kTightKernPx},
    {'F', 'a', kTightKernPx},
    {'F', 'i', kTightKernPx},
    {'L', 'T', kTightKernPx},
    {'L', 'y', kTightKernPx},
    {'P', 'a', kTightKernPx},
    {'T', 'a', kTightKernPx},
    {'T', 'o', kTightKernPx},
    {'T', 'y', kTightKernPx},
    {'V', 'a', kTightKernPx},
    {'W', 'a', kTightKernPx},
    {'Y', 'o', kTightKernPx},
}};

[[nodiscard]] u8 DefaultAdvanceForCell(u32 cell) noexcept {
    if (cell == kBlankGlyphCell) return kDefaultNarrowAdvance;
    // Narrow punctuation & thin glyphs: ! . , i l I 1
    if (cell == kExclamationGlyph || cell == 1u || cell == kPunctuationGlyphStart + 2u ||
        cell == kPunctuationGlyphStart + kPeriodPunctOffset || cell == kUpperGlyphStart + kLetterIOffset ||
        cell == kLowerGlyphStart + kLetterIOffset || cell == kLowerGlyphStart + kLetterLOffset) {
        return kDefaultNarrowAdvance;
    }
    // Wide capitals: M, W
    if (cell == kUpperGlyphStart + kLetterMOffset || cell == kUpperGlyphStart + kLetterWOffset ||
        cell == kLowerGlyphStart + kLetterMOffset || cell == kLowerGlyphStart + kLetterWOffset) {
        return kDefaultWideAdvance;
    }
    return kDefaultMediumAdvance;
}

[[nodiscard]] u32 BindAtlas(sim::RenderFrameOutput& frame, const sim::RenderImage& img) {
    frame.images.push_back({0.0f, 0.0f, 0.0f, 0.0f, img.width, img.height, {}, 0u, img.rgba});
    return static_cast<u32>(frame.images.size());
}

void EmitGlyphQuad(sim::RenderFrameOutput& frame, u32 tex, Vec2 a, Vec2 b, Vec2 uv0, Vec2 uv1, Vec4 color, u32 layer) {
    const Vec2 c{b.x, a.y};
    const Vec2 d{a.x, b.y};
    const Vec2 u{uv1.x, uv0.y};
    const Vec2 v{uv0.x, uv1.y};
    frame.triangles.push_back({a, c, d, color, layer, tex, uv0, u, v, sim::BlendMode::Alpha});
    frame.triangles.push_back({c, b, d, color, layer, tex, u, uv1, v, sim::BlendMode::Alpha});
}

} // namespace

f32 BitmapFontMetrics::KerningPx(char prev, char next) noexcept {
    for (const auto& pair : kRetailKerningPairs) {
        if (pair.first == prev && pair.second == next) {
            return pair.delta_px;
        }
    }
    return 0.0f;
}

BitmapFontMetrics BuildFontMetrics(const sim::RenderImage& latin_atlas) noexcept {
    BitmapFontMetrics metrics{};
    for (u32 cell = 0u; cell < kFontGlyphCount; ++cell) {
        const u8 adv = DefaultAdvanceForCell(cell);
        metrics.glyphs[cell] = GlyphMetric{.left_bearing = 0u, .width = adv, .advance = adv};
    }

    const u32 min_w = kFontAtlasColumns * kFontCellWidthPx;
    const u32 min_h = kFontAtlasRows * kFontCellHeightPx;
    if (latin_atlas.width < min_w || latin_atlas.height < min_h ||
        latin_atlas.rgba.size() < usize{latin_atlas.width} * latin_atlas.height * kRgbaStride) {
        return metrics;
    }

    metrics.calibrated_from_atlas = true;
    for (u32 cell = 0u; cell < kBlankGlyphCell; ++cell) {
        const u32 origin_x = (cell % kFontAtlasColumns) * kFontCellWidthPx;
        const u32 origin_y = (cell / kFontAtlasColumns) * kFontCellHeightPx;
        u32 min_col = kFontCellWidthPx;
        u32 max_col = 0u;
        bool any_opaque = false;

        for (u32 row = 0u; row < kFontCellHeightPx; ++row) {
            for (u32 col = 0u; col < kFontCellWidthPx; ++col) {
                const usize px = (usize{origin_y + row} * latin_atlas.width + (origin_x + col)) * kRgbaStride;
                const u8 alpha = std::to_integer<u8>(latin_atlas.rgba[px + kAlphaByteOffset]);
                if (alpha >= kAlphaThreshold) {
                    any_opaque = true;
                    min_col = std::min(min_col, col);
                    max_col = std::max(max_col, col);
                }
            }
        }

        if (any_opaque) {
            const u8 w = static_cast<u8>(std::max<u32>(kMinGlyphWidthPx, max_col - min_col + 1u));
            const u8 adv =
                static_cast<u8>(std::min<u32>(kFontCellWidthPx + metrics.tracking_px, u32{w} + metrics.tracking_px));
            metrics.glyphs[cell] = GlyphMetric{
                .left_bearing = static_cast<u8>(min_col),
                .width = w,
                .advance = adv,
            };
        }
    }
    return metrics;
}

namespace {

[[nodiscard]] Opt<u32> AsciiToGlyphCell(char c) noexcept {
    if (c == ' ') return kBlankGlyphCell;
    if (c >= 'A' && c <= 'Z') return static_cast<u32>(c - 'A') + kUpperGlyphStart;
    if (c >= 'a' && c <= 'z') return static_cast<u32>(c - 'a') + kLowerGlyphStart;
    if (c >= '0' && c <= '9') return static_cast<u32>(c - '0');
    switch (c) {
    case '?':
        return kQuestionGlyph;
    case '!':
        return kExclamationGlyph;
    case '+':
        return kPlusGlyph;
    case '~':
        return kTildeGlyph;
    default:
        break;
    }
    constexpr StrView kPunctuation = "(),-./=";
    const auto idx = kPunctuation.find(c);
    return idx != StrView::npos ? Opt<u32>{static_cast<u32>(idx) + kPunctuationGlyphStart} : std::nullopt;
}

struct ParsedGlyph {
    u32 cell;
    char ch;
};

constexpr usize kGlyphInlineCap = 64u;

[[nodiscard]] bool ParseGlyphString(StrView text, ::core::SmallVector<ParsedGlyph, kGlyphInlineCap>& out) {
    out.reserve(text.size());
    StrView cur = text;
    while (!cur.empty()) {
        const char ch = cur.front();
        const auto cell = NextRetailGlyphCell(cur);
        if (!cell) return false;
        out.push_back({*cell, ch});
    }
    return true;
}

} // namespace

Opt<u32> NextRetailGlyphCell(StrView& text) noexcept {
    if (text.empty()) return std::nullopt;
    constexpr std::array<StrView, kArrowCount> kArrows{"↑", "↓", "←", "→"};
    for (usize i = 0u; i < kArrows.size(); ++i) {
        if (!text.starts_with(kArrows[i])) continue;
        text.remove_prefix(kArrows[i].size());
        return kArrowGlyphStart + static_cast<u32>(i);
    }
    const char c = text.front();
    text.remove_prefix(1u);
    return AsciiToGlyphCell(c);
}

f32 MeasureProportionalTextPx(const BitmapFontMetrics& metrics, StrView text, f32 height_px) noexcept {
    if (text.empty() || height_px <= 0.0f) return 0.0f;
    const f32 scale = height_px / static_cast<f32>(kFontCellHeightPx);
    f32 width = 0.0f;
    char prev_ascii = '\0';
    StrView cursor = text;
    while (!cursor.empty()) {
        const char ch = cursor.front();
        const auto cell = NextRetailGlyphCell(cursor);
        if (!cell) {
            if (ch == ':') {
                StrView dot = ".";
                if (const auto dot_cell = NextRetailGlyphCell(dot)) {
                    width += static_cast<f32>(metrics.glyphs[*dot_cell].advance) * scale;
                } else {
                    width += static_cast<f32>(metrics.space_advance) * scale;
                }
            } else {
                width += static_cast<f32>(metrics.space_advance) * scale;
            }
            prev_ascii = '\0';
            continue;
        }
        if (prev_ascii != '\0') {
            width += BitmapFontMetrics::KerningPx(prev_ascii, ch) * scale;
        }
        const f32 adv = (*cell == kBlankGlyphCell) ? static_cast<f32>(metrics.space_advance)
                                                   : static_cast<f32>(metrics.glyphs[*cell].advance);
        width += adv * scale;
        prev_ascii = ch;
    }
    return std::max(0.0f, width);
}

u32 DrawProportionalText(sim::RenderFrameOutput& frame, Span<const sim::RenderImage> art,
                         const BitmapFontMetrics& metrics, f32 norm_x, f32 norm_y, f32 norm_height, StrView text,
                         Vec4 color, u32 layer, u32 viewport_w, u32 viewport_h) {
    const usize latin_idx = std::to_underlying(UIArt::Latin);
    if (latin_idx >= art.size() || viewport_w == 0u || viewport_h == 0u || text.empty() || norm_height <= 0.0f) {
        return 0u;
    }
    const auto& latin = art[latin_idx];
    if (latin.width == 0u || latin.height == 0u) return 0u;

    ::core::SmallVector<ParsedGlyph, kGlyphInlineCap> parsed;
    if (!ParseGlyphString(text, parsed)) return 0u;

    const Vec2 vp{static_cast<f32>(viewport_w), static_cast<f32>(viewport_h)};
    const f32 height_px = std::round(norm_height * vp.y);
    const f32 scale = height_px / static_cast<f32>(kFontCellHeightPx);
    const f32 total_w_norm = MeasureProportionalTextPx(metrics, text, height_px) / vp.x;
    if (norm_x + total_w_norm > kMaxLabelRight) return 0u;

    const bool dark = std::max({color.x, color.y, color.z}) < kDarkInkLumaThreshold;
    const Vec4 ink = dark ? Vec4{kDarkInkChannel, kDarkInkChannel, kDarkInkChannel, color.w} : color * kBrightInkGain;
    const u32 font_tex = BindAtlas(frame, latin);

    f32 pen_x = std::round(norm_x * vp.x);
    const f32 pen_y = std::round(norm_y * vp.y);
    char prev_ch = '\0';
    u32 emitted = 0u;

    for (const auto& g : parsed) {
        if (prev_ch != '\0') {
            pen_x += BitmapFontMetrics::KerningPx(prev_ch, g.ch) * scale;
        }
        if (g.cell != kBlankGlyphCell) {
            const GlyphMetric& gm = metrics.glyphs[g.cell];
            const u32 col_x = (g.cell % kFontAtlasColumns) * kFontCellWidthPx + gm.left_bearing;
            const u32 row_y = (g.cell / kFontAtlasColumns) * kFontCellHeightPx + (dark ? kFontDarkRowOffsetPx : 0u);
            const f32 gw_px = std::max(1.0f, std::round(static_cast<f32>(gm.width) * scale));
            const f32 gy_px = pen_y + (g.cell == kLowerGCell ? std::round(kLowerGDescenderShiftTexels * scale) : 0.0f);
            const Vec2 p0{pen_x / vp.x, gy_px / vp.y};
            const Vec2 p1{(pen_x + gw_px) / vp.x, (gy_px + height_px) / vp.y};
            const Vec2 uv0{static_cast<f32>(col_x), static_cast<f32>(row_y)};
            const Vec2 uv1{static_cast<f32>(col_x + gm.width), static_cast<f32>(row_y + kFontCellHeightPx)};
            EmitGlyphQuad(frame, font_tex, p0, p1, uv0, uv1, ink, layer);
            ++emitted;
            pen_x += static_cast<f32>(gm.advance) * scale;
        } else {
            pen_x += static_cast<f32>(metrics.space_advance) * scale;
        }
        prev_ch = g.ch;
    }
    return emitted;
}

u32 ApplyProportionalMenuFont(sim::RenderFrameOutput& frame, Span<const sim::RenderImage> art,
                              const BitmapFontMetrics& metrics, u32 viewport_w, u32 viewport_h) {
    u32 total_emitted = 0u;
    std::erase_if(frame.labels, [&](const sim::RenderLabel& line) {
        const u32 count = DrawProportionalText(frame, art, metrics, line.x, line.y, line.height, line.text, line.rgba,
                                               line.layer, viewport_w, viewport_h);
        if (count == 0u && !line.text.empty()) return false;
        total_emitted += count;
        return true;
    });
    return total_emitted;
}

} // namespace bof3::ui
