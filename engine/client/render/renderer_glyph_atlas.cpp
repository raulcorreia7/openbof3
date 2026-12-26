#include "renderer_internal.hpp"

#include <algorithm>
#include <bit>
#include <cstdlib>
#include <filesystem>
#include <span>
#include <vector>

namespace client::detail {
namespace {

void BuildPlatformFontCandidates(std::vector<Str>& primary, std::vector<Str>& fallbacks) {
#if defined(_WIN32)
    const char* windir_env = std::getenv("WINDIR");
    const Str fonts_dir = Str(windir_env != nullptr && *windir_env != '\0' ? windir_env : "C:/Windows") + "/Fonts/";
    primary = {fonts_dir + "segoeui.ttf", fonts_dir + "arial.ttf", fonts_dir + "YuGothR.ttc",
               fonts_dir + "msgothic.ttc"};
    fallbacks = {fonts_dir + "YuGothR.ttc", fonts_dir + "msgothic.ttc", fonts_dir + "malgun.ttf",
                 fonts_dir + "seguisym.ttf", fonts_dir + "arial.ttf"};
#elif defined(__APPLE__)
    primary = {"/System/Library/Fonts/Supplemental/Arial.ttf", "/System/Library/Fonts/Helvetica.ttc",
               "/System/Library/Fonts/Hiragino Sans GB.ttc"};
    fallbacks = {"/System/Library/Fonts/Hiragino Sans GB.ttc", "/System/Library/Fonts/AppleSDGothicNeo.ttc",
                 "/System/Library/Fonts/Supplemental/Arial Unicode.ttf",
                 "/System/Library/Fonts/Supplemental/Arial.ttf"};
#elif defined(__ANDROID__)
    primary = {"/system/fonts/Roboto-Regular.ttf", "/system/fonts/NotoSansCJK-Regular.ttc",
               "/system/fonts/DroidSansFallback.ttf"};
    fallbacks = {"/system/fonts/NotoSansCJK-Regular.ttc", "/system/fonts/NotoSansArabic-Regular.ttf",
                 "/system/fonts/DroidSansFallback.ttf", "/system/fonts/Roboto-Regular.ttf"};
#else
    primary = {
        "/usr/share/fonts/noto/NotoSans-Regular.ttf",       "/usr/share/fonts/noto-cjk/NotoSansCJK-Regular.ttc",
        "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf",  "/usr/share/fonts/TTF/DejaVuSans.ttf",
        "/usr/share/fonts/Adwaita/AdwaitaSans-Regular.ttf",
    };
    fallbacks = {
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
#endif
}

} // namespace

bool GlyphAtlas::Load(cstr path) {
    std::vector<Str> primary_candidates;
    std::vector<Str> fallback_candidates;
    BuildPlatformFontCandidates(primary_candidates, fallback_candidates);

    Str primary_loaded;
    if (path != nullptr) {
        if (!shaper.LoadFontFile(path, kFontSize)) return false;
        primary_loaded = path;
    } else {
        for (const Str& font : primary_candidates) {
            if (shaper.LoadFontFile(font, kFontSize)) {
                primary_loaded = font;
                break;
            }
        }
        if (primary_loaded.empty()) return false;
    }

    std::error_code ec;
    for (const Str& fb : fallback_candidates) {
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
