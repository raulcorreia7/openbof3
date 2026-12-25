#pragma once

#include <bof3/assets/schema/ui_art.hpp>
#include <engine/core/math.hpp>
#include <engine/core/strings.hpp>
#include <openbof/sdk/host_bridge.hpp>

#include <array>

namespace bof3::ui {

using ::core::f32;
using ::core::Opt;
using ::core::Span;
using ::core::StrView;
using ::core::u32;
using ::core::u8;
using ::core::Vec4;

inline constexpr u32 kFontAtlasColumns = 31u;
inline constexpr u32 kFontAtlasRows = 3u;
inline constexpr u32 kFontGlyphCount = kFontAtlasColumns * kFontAtlasRows + 1u; // +1 for space cell
inline constexpr u32 kFontCellWidthPx = 8u;
inline constexpr u32 kFontCellHeightPx = 12u;
inline constexpr u32 kFontDarkRowOffsetPx = 36u;

struct GlyphMetric {
    u8 left_bearing = 0u;
    u8 width = static_cast<u8>(kFontCellWidthPx);
    u8 advance = static_cast<u8>(kFontCellWidthPx);
};

// Proportional bitmap font metrics extracted from the retail UIArt::Latin glyph sheet + kerning pairs.
struct BitmapFontMetrics {
    std::array<GlyphMetric, kFontGlyphCount> glyphs{};
    u8 space_advance = 4u;
    u8 tracking_px = 1u;
    bool calibrated_from_atlas = false;

    [[nodiscard]] static f32 KerningPx(char prev, char next) noexcept;
};

// Builds retail proportional glyph metrics by scanning non-transparent pixel columns in UIArt::Latin.
// Falls back to retail proportional defaults if the atlas image is empty.
[[nodiscard]] BitmapFontMetrics BuildFontMetrics(const sim::RenderImage& latin_atlas) noexcept;

// Maps the next UTF-8 character/arrow in `text` to a retail UIArt::Latin cell index.
[[nodiscard]] Opt<u32> NextRetailGlyphCell(StrView& text) noexcept;

// Measures proportional pixel width of `text` at logical `height_px`.
[[nodiscard]] f32 MeasureProportionalTextPx(const BitmapFontMetrics& metrics, StrView text, f32 height_px) noexcept;

// Emits proportional textured quads for `text` directly into `frame` using UIArt::Latin.
// Returns the number of glyphs emitted (0 if UIArt::Latin is unavailable or text is unsupported).
u32 DrawProportionalText(sim::RenderFrameOutput& frame, Span<const sim::RenderImage> art,
                         const BitmapFontMetrics& metrics, f32 norm_x, f32 norm_y, f32 norm_height, StrView text,
                         Vec4 color, u32 layer, u32 viewport_w, u32 viewport_h);

// Converts all eligible labels in `frame.labels` into proportional retail bitmap glyph quads.
u32 ApplyProportionalMenuFont(sim::RenderFrameOutput& frame, Span<const sim::RenderImage> art,
                              const BitmapFontMetrics& metrics, u32 viewport_w, u32 viewport_h);

} // namespace bof3::ui
