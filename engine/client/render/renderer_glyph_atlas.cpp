#include "renderer_internal.hpp"

#include <algorithm>
#include <bit>
#include <filesystem>
#include <span>

namespace client::detail {

bool GlyphAtlas::Load(cstr path) {
    Str primary_loaded;
    if (path != nullptr) {
        if (!shaper.LoadFontFile(path, kFontSize)) return false;
        primary_loaded = path;
    } else {
        constexpr std::array kFonts{
            "/usr/share/fonts/noto/NotoSans-Regular.ttf",       "/usr/share/fonts/noto-cjk/NotoSansCJK-Regular.ttc",
            "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf",  "/usr/share/fonts/TTF/DejaVuSans.ttf",
            "/usr/share/fonts/Adwaita/AdwaitaSans-Regular.ttf",
        };
        for (cstr font : kFonts) {
            if (shaper.LoadFontFile(font, kFontSize)) {
                primary_loaded = font;
                break;
            }
        }
        if (primary_loaded.empty()) return false;
    }

    constexpr std::array kFallbacks{
        "/usr/share/fonts/noto-cjk/NotoSansCJK-Regular.ttc",
        "/usr/share/fonts/noto/NotoSans-Regular.ttf",
        "/usr/share/fonts/noto/NotoSansArabic-Regular.ttf",
        "/usr/share/fonts/noto/NotoNaskhArabic-Regular.ttf",
        "/usr/share/fonts/noto/NotoSansHebrew-Regular.ttf",
        "/usr/share/fonts/noto/NotoSansDevanagari-Regular.ttf",
        "/usr/share/fonts/noto/NotoSansThai-Regular.ttf",
        "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf",
        "/usr/share/fonts/TTF/DejaVuSans.ttf",
        "/usr/share/fonts/Adwaita/AdwaitaSans-Regular.ttf",
    };
    std::error_code ec;
    for (cstr fb : kFallbacks) {
        if (primary_loaded == fb) continue;
        if (!std::filesystem::exists(fb, ec) || ec) continue;
        (void)shaper.AddFallbackFont(fb);
    }
    return true;
}

Opt<Glyph> GlyphAtlas::find(u32 id, u32 font_index) {
    const u64 key = (u64{font_index} << 32u) | u64{id};
    if (auto it = m_glyphs.find(key); it != m_glyphs.end()) return it->second;
    const auto bitmap = shaper.RasterizeGlyph(id, font_index);
    if (!bitmap || bitmap->width >= kWidth) return std::nullopt;
    if (m_x + bitmap->width >= kWidth) {
        m_x = 1;
        m_y = m_bottom;
    }
    m_bottom = std::max(m_bottom, m_y + bitmap->height + 1);
    // Keep a transparent border around glyphs for linear filtering.
    if (m_bottom > m_height) {
        m_height = std::bit_ceil(m_bottom);
        m_pixels.resize(static_cast<usize>(kWidth) * m_height, Pixel{kWhiteChannel, kWhiteChannel, kWhiteChannel, 0});
    }
    constexpr usize kAlphaIndex = 3u;
    for (u32 row = 0; row < bitmap->height; ++row) {
        for (u32 col = 0; col < bitmap->width; ++col) {
            m_pixels[(m_y + row) * kWidth + m_x + col][kAlphaIndex] = bitmap->coverage[row * bitmap->width + col];
        }
    }
    const Glyph glyph{{m_x, m_y}, {bitmap->width, bitmap->height}, {bitmap->left, -bitmap->top}};
    m_x += bitmap->width + 1;
    m_dirty = true;
    m_glyphs.emplace(key, glyph);
    return glyph;
}

bool GlyphAtlas::Upload(Device& device) {
    if (!m_dirty) return true;
    // A single white texel lets solid shapes share draw calls with text.
    constexpr usize kAlphaIndex = 3u;
    m_pixels.front()[kAlphaIndex] = kWhiteChannel;
    if (!texture.resize(device, {kWidth, m_height}, false) ||
        !device.UploadTextureRgba8(texture.handle, std::as_bytes(std::span{m_pixels})))
        return false;
    m_dirty = false;
    return true;
}

} // namespace client::detail
