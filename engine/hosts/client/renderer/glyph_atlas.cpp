#include "internal.hpp"

#include <algorithm>
#include <bit>
#include <filesystem>
#include <span>

namespace engine::client::detail {

bool GlyphAtlas::load(cstr path) {
    Str primary_loaded;
    if (path != nullptr) {
        if (!shaper.load_font_file(path, font_size)) return false;
        primary_loaded = path;
    } else {
        constexpr std::array fonts{
            "/usr/share/fonts/noto/NotoSans-Regular.ttf",       "/usr/share/fonts/noto-cjk/NotoSansCJK-Regular.ttc",
            "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf",  "/usr/share/fonts/TTF/DejaVuSans.ttf",
            "/usr/share/fonts/Adwaita/AdwaitaSans-Regular.ttf",
        };
        for (cstr font : fonts) {
            if (shaper.load_font_file(font, font_size)) {
                primary_loaded = font;
                break;
            }
        }
        if (primary_loaded.empty()) return false;
    }

    constexpr std::array fallbacks{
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
    for (cstr fb : fallbacks) {
        if (primary_loaded == fb) continue;
        if (!std::filesystem::exists(fb, ec) || ec) continue;
        (void)shaper.add_fallback_font(fb);
    }
    return true;
}

Opt<Glyph> GlyphAtlas::find(u32 id, u32 font_index) {
    const u64 key = (u64{font_index} << 32u) | u64{id};
    if (auto it = glyphs.find(key); it != glyphs.end()) return it->second;
    const auto bitmap = shaper.rasterize_glyph(id, font_index);
    if (!bitmap || bitmap->width >= width) return std::nullopt;
    if (x + bitmap->width >= width) {
        x = 1;
        y = bottom;
    }
    bottom = std::max(bottom, y + bitmap->height + 1);
    // Keep a transparent border around glyphs for linear filtering.
    if (bottom > height) {
        height = std::bit_ceil(bottom);
        pixels.resize(static_cast<usize>(width) * height, {255, 255, 255, 0});
    }
    for (u32 row = 0; row < bitmap->height; ++row) {
        for (u32 col = 0; col < bitmap->width; ++col) {
            pixels[(y + row) * width + x + col][3] = bitmap->coverage[row * bitmap->width + col];
        }
    }
    const Glyph glyph{{x, y}, {bitmap->width, bitmap->height}, {bitmap->left, -bitmap->top}};
    x += bitmap->width + 1;
    dirty = true;
    glyphs.emplace(key, glyph);
    return glyph;
}

bool GlyphAtlas::upload(Device& device) {
    if (!dirty) return true;
    // A single white texel lets solid shapes share draw calls with text.
    pixels.front()[3] = 255;
    if (!texture.resize(device, {width, height}, false) ||
        !device.upload_texture_rgba8(texture.handle, std::as_bytes(std::span{pixels})))
        return false;
    dirty = false;
    return true;
}

} // namespace engine::client::detail
