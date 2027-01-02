#pragma once

#include <engine/core/strings.hpp>
#include <engine/core/types.hpp>

#include <memory>
#include <vector>

namespace io {
class Vfs;
class Mount;
} // namespace io

namespace client {

using FontBytes = std::shared_ptr<const std::vector<core::byte>>;
struct UiFonts {
    FontBytes regular;
    FontBytes bold;
    std::vector<FontBytes> fallbacks;
    bool overridden = false;
};

// One selection owns the font buffers and projects resolved image slots onto the game VFS.
struct UiAssets {
    UiFonts fonts;
    std::shared_ptr<const io::Mount> images;
};

struct OverlayFileLoader;
[[nodiscard]] FontBytes ResolveFontReference(core::StrView path, const OverlayFileLoader& loader);
[[nodiscard]] UiAssets ResolveUiAssets(const io::Vfs& files, core::StrView font = {}, bool vanilla = false);

using core::f32;
using core::i32;
using core::Opt;
using core::StrView;
using core::u32;
using core::u8;

struct ShapedGlyph {
    u32 glyph_id = 0;
    u32 cluster = 0;
    f32 x_advance = 0.0f;
    f32 y_advance = 0.0f;
    f32 x_offset = 0.0f;
    f32 y_offset = 0.0f;
    f32 sdf_width = 0.0f;
    f32 sdf_height = 0.0f;
    u32 font_index = 0;
};

struct ShapedRun {
    std::vector<ShapedGlyph> glyphs;
    f32 total_advance_x = 0.0f;
    bool rtl = false;
};

inline constexpr u32 kDefaultFontPixelSizePx = 24u;

struct GlyphBitmap {
    i32 left = 0;
    i32 top = 0;
    u32 width = 0;
    u32 height = 0;
    std::vector<u8> coverage;
};

struct FontMetrics {
    f32 ascent = 0.0f;
    f32 descent = 0.0f;
    f32 line_height = 0.0f;
    f32 x_height = 0.0f;
};

class TextShaper {
public:
    TextShaper();
    ~TextShaper();
    TextShaper(TextShaper&&) noexcept;
    TextShaper& operator=(TextShaper&&) noexcept;
    [[nodiscard]] bool LoadFace(FontBytes bytes, u32 pixel_size = kDefaultFontPixelSizePx);
    [[nodiscard]] bool AddFallbackFace(FontBytes bytes);

    TextShaper(const TextShaper&) = delete;
    TextShaper& operator=(const TextShaper&) = delete;

    [[nodiscard]] bool LoadFontMemory(core::ByteSpan font_bytes, u32 pixel_size = kDefaultFontPixelSizePx);
    [[nodiscard]] bool SetFonts(const UiFonts& fonts, u32 pixel_size);
    [[nodiscard]] FontMetrics Metrics() const noexcept;
    [[nodiscard]] Opt<GlyphBitmap> RasterizeGlyph(u32 glyph_id, u32 font_index = 0) const;
    [[nodiscard]] ShapedRun ShapeUtf8(StrView utf8_text, bool rtl = false) const;

private:
    struct Impl;
    std::unique_ptr<Impl> m_impl;
};

} // namespace client
