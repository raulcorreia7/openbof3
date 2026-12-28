#include "renderer_internal.hpp"

#include <algorithm>
#include <bit>
#include <cstdlib>
#include <filesystem>
#include <span>
#include <vector>

namespace client::internal {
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

Opt<Glyph> GlyphAtlas::Find(u32 id, u32 font_index) {
    constexpr u32 kFontIndexShift = 32u;
    const u64 key = (u64{font_index} << kFontIndexShift) | u64{id};
    if (auto it = m_glyphs.find(key); it != m_glyphs.end()) return it->second;
    const auto bitmap = shaper.RasterizeGlyph(id, font_index);
    if (!bitmap || bitmap->width >= kWidth) return std::nullopt;
    if (m_x + bitmap->width >= kWidth) {
        m_x = 1;
        m_y = m_bottom;
    }
    m_bottom = std::max(m_bottom, m_y + bitmap->height + 1);
    if (m_bottom > m_height) {
        m_height = std::bit_ceil(m_bottom);
        m_pixels.resize(static_cast<usize>(kWidth) * m_height, 0u);
        m_full_upload = true;
    }
    for (u32 row = 0; row < bitmap->height; ++row) {
        for (u32 col = 0; col < bitmap->width; ++col) {
            m_pixels[(m_y + row) * kWidth + m_x + col] = bitmap->coverage[row * bitmap->width + col];
        }
    }
    if (bitmap->height > 0u) {
        m_dirty_y_min = std::min(m_dirty_y_min, m_y);
        m_dirty_y_max = std::max(m_dirty_y_max, m_y + bitmap->height);
    }
    const Glyph glyph{{m_x, m_y}, {bitmap->width, bitmap->height}, {bitmap->left, -bitmap->top}};
    m_x += bitmap->width + 1;
    m_dirty = true;
    m_glyphs.emplace(key, glyph);
    return glyph;
}

bool GlyphAtlas::Upload(Device& device) {
    if (!m_dirty) return true;
    // A single full-coverage texel at (0, 0) lets solid shapes share draw calls with text.
    m_pixels.front() = kWhiteChannel;
    m_use_r8_format = device.CachedCapabilities().supports_r8_textures;
    const TextureFormat target_fmt = m_use_r8_format ? TextureFormat::R8Unorm : TextureFormat::RGBA8Unorm;
    const bool needs_realloc =
        !texture.handle || texture.size != UVec2{kWidth, m_height} || texture.format != target_fmt;
    if (needs_realloc) {
        if (!texture.Resize(device, {kWidth, m_height}, false, target_fmt)) return false;
        m_full_upload = true;
    }

    bool ok = false;
    if (m_use_r8_format) {
        if (m_full_upload || m_dirty_y_min >= m_dirty_y_max || m_dirty_y_max > m_height) {
            ok = device.UploadTextureR8(texture.handle, std::as_bytes(std::span{m_pixels}));
        } else {
            // Destination-offset dirty-row upload retains unchanged glyphs without full atlas re-upload.
            const u32 dirty_rows = m_dirty_y_max - m_dirty_y_min;
            const usize byte_offset = static_cast<usize>(m_dirty_y_min) * kWidth;
            const usize byte_count = static_cast<usize>(dirty_rows) * kWidth;
            const rhi::TextureRegionUpload region{0u, m_dirty_y_min, kWidth, dirty_rows};
            ok = device.UploadTextureRegionR8(texture.handle, region,
                                              std::as_bytes(std::span{m_pixels}.subspan(byte_offset, byte_count)));
        }
    } else {
        constexpr usize kRgbaChannels = 4u;
        std::vector<u8> rgba(m_pixels.size() * kRgbaChannels, kWhiteChannel);
        for (usize i = 0u; i < m_pixels.size(); ++i) {
            rgba[i * kRgbaChannels + 3u] = m_pixels[i];
        }
        ok = device.UploadTextureRgba8(texture.handle, std::as_bytes(std::span{rgba}));
    }
    if (!ok) return false;
    m_dirty = false;
    m_full_upload = false;
    m_dirty_y_min = m_height;
    m_dirty_y_max = 0u;
    return true;
}

} // namespace client::internal
