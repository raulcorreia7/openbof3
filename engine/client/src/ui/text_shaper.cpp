#include <engine/client/ui.hpp>

#include <algorithm>
#include <cmath>
#include <ft2build.h>
#include FT_FREETYPE_H
#include <hb-ft.h>
#include <hb.h>

namespace engine::client {

namespace {

struct DecodedCodepoint {
    u32 cp = 0;
    usize offset = 0;
    usize length = 1;
};

enum class DirClass : u8 {
    Neutral = 0,
    Ltr = 1,
    Rtl = 2,
    Digit = 3,
};

struct ScriptRun {
    usize byte_start = 0;
    usize byte_len = 0;
    u32 font_index = 0;
    bool rtl = false;
};

[[nodiscard]] std::vector<DecodedCodepoint> decode_utf8(StrView text) {
    std::vector<DecodedCodepoint> out;
    out.reserve(text.size());
    usize i = 0;
    while (i < text.size()) {
        const auto b0 = static_cast<u8>(text[i]);
        u32 cp = 0xFFFDu;
        usize len = 1;
        if (b0 < 0x80u) {
            cp = b0;
            len = 1;
        } else if ((b0 & 0xE0u) == 0xC0u && i + 1 < text.size()) {
            const auto b1 = static_cast<u8>(text[i + 1]);
            if ((b1 & 0xC0u) == 0x80u) {
                cp = (static_cast<u32>(b0 & 0x1Fu) << 6u) | static_cast<u32>(b1 & 0x3Fu);
                len = 2;
            }
        } else if ((b0 & 0xF0u) == 0xE0u && i + 2 < text.size()) {
            const auto b1 = static_cast<u8>(text[i + 1]);
            const auto b2 = static_cast<u8>(text[i + 2]);
            if ((b1 & 0xC0u) == 0x80u && (b2 & 0xC0u) == 0x80u) {
                cp = (static_cast<u32>(b0 & 0x0Fu) << 12u) | (static_cast<u32>(b1 & 0x3Fu) << 6u) |
                     static_cast<u32>(b2 & 0x3Fu);
                len = 3;
            }
        } else if ((b0 & 0xF8u) == 0xF0u && i + 3 < text.size()) {
            const auto b1 = static_cast<u8>(text[i + 1]);
            const auto b2 = static_cast<u8>(text[i + 2]);
            const auto b3 = static_cast<u8>(text[i + 3]);
            if ((b1 & 0xC0u) == 0x80u && (b2 & 0xC0u) == 0x80u && (b3 & 0xC0u) == 0x80u) {
                cp = (static_cast<u32>(b0 & 0x07u) << 18u) | (static_cast<u32>(b1 & 0x3Fu) << 12u) |
                     (static_cast<u32>(b2 & 0x3Fu) << 6u) | static_cast<u32>(b3 & 0x3Fu);
                len = 4;
            }
        }
        out.push_back(DecodedCodepoint{cp, i, len});
        i += len;
    }
    return out;
}

// Covers Hebrew and Arabic Unicode blocks that mandate RTL shaping.
[[nodiscard]] constexpr bool is_strong_rtl_codepoint(u32 cp) noexcept {
    return (cp >= 0x0590u && cp <= 0x05FFu) || (cp >= 0x0600u && cp <= 0x06FFu) || (cp >= 0x0750u && cp <= 0x077Fu) ||
           (cp >= 0x08A0u && cp <= 0x08FFu) || (cp >= 0xFB50u && cp <= 0xFDFFu) || (cp >= 0xFE70u && cp <= 0xFEFFu);
}

[[nodiscard]] constexpr bool is_neutral_codepoint(u32 cp) noexcept {
    return cp <= 0x2Fu || (cp >= 0x3Au && cp <= 0x40u) || (cp >= 0x5Bu && cp <= 0x60u) ||
           (cp >= 0x7Bu && cp <= 0x7Fu) || cp == 0x00A0u || (cp >= 0x0300u && cp <= 0x036Fu) ||
           (cp >= 0x2000u && cp <= 0x206Fu);
}

[[nodiscard]] constexpr DirClass classify_codepoint(u32 cp) noexcept {
    if (is_strong_rtl_codepoint(cp)) return DirClass::Rtl;
    if (cp >= '0' && cp <= '9') return DirClass::Digit;
    if (is_neutral_codepoint(cp)) return DirClass::Neutral;
    return DirClass::Ltr;
}

} // namespace

// --- TextShaper (HarfBuzz + FreeType2) ---

struct TextShaper::Impl {
    struct FontEntry {
        FT_Face ft_face = nullptr;
        hb_font_t* hb_font = nullptr;
    };

    FT_Library ft_lib = nullptr;
    std::vector<FontEntry> fonts;
    u32 pixel_size = 24;

    Impl() { (void)FT_Init_FreeType(&ft_lib); }

    void clear_fonts() noexcept {
        for (FontEntry& entry : fonts) {
            if (entry.hb_font != nullptr) {
                hb_font_destroy(entry.hb_font);
                entry.hb_font = nullptr;
            }
            if (entry.ft_face != nullptr) {
                FT_Done_Face(entry.ft_face);
                entry.ft_face = nullptr;
            }
        }
        fonts.clear();
    }

    [[nodiscard]] bool append_font(StrView ttf_path) {
        if (ft_lib == nullptr || ttf_path.empty()) return false;
        const Str path_str(ttf_path);
        FT_Face face = nullptr;
        if (FT_New_Face(ft_lib, path_str.c_str(), 0, &face) != 0) {
            return false;
        }
        if (FT_Set_Pixel_Sizes(face, 0, pixel_size) != 0) {
            FT_Done_Face(face);
            return false;
        }
        hb_font_t* hb = hb_ft_font_create_referenced(face);
        if (hb == nullptr) {
            FT_Done_Face(face);
            return false;
        }
        fonts.push_back(FontEntry{face, hb});
        return true;
    }

    [[nodiscard]] bool font_supports(u32 font_index, u32 cp) const noexcept {
        return font_index < fonts.size() && fonts[font_index].ft_face != nullptr &&
               FT_Get_Char_Index(fonts[font_index].ft_face, cp) != 0u;
    }

    [[nodiscard]] u32 find_font_for(u32 cp) const noexcept {
        for (u32 i = 0; i < static_cast<u32>(fonts.size()); ++i) {
            if (font_supports(i, cp)) return i;
        }
        return 0u;
    }

    ~Impl() {
        clear_fonts();
        if (ft_lib != nullptr) {
            FT_Done_FreeType(ft_lib);
            ft_lib = nullptr;
        }
    }
};

TextShaper::TextShaper() : impl_(std::make_unique<Impl>()) {}

TextShaper::~TextShaper() = default;

bool TextShaper::load_font_file(StrView ttf_path, u32 pixel_size) {
    if (impl_->ft_lib == nullptr || ttf_path.empty()) return false;
    impl_->clear_fonts();
    impl_->pixel_size = pixel_size;
    return impl_->append_font(ttf_path);
}

bool TextShaper::add_fallback_font(StrView ttf_path) {
    return impl_->append_font(ttf_path);
}

Opt<GlyphBitmap> TextShaper::rasterize_glyph(u32 glyph_id, u32 font_index) const {
    if (font_index >= impl_->fonts.size()) return std::nullopt;
    FT_Face face = impl_->fonts[font_index].ft_face;
    if (face == nullptr || FT_Load_Glyph(face, glyph_id, FT_LOAD_RENDER | FT_LOAD_NO_BITMAP) != 0) {
        return std::nullopt;
    }
    const auto& bitmap = face->glyph->bitmap;
    if (bitmap.pixel_mode != FT_PIXEL_MODE_GRAY) return std::nullopt;

    // The slot belongs to the face and the next glyph load replaces it.
    GlyphBitmap out{face->glyph->bitmap_left, face->glyph->bitmap_top, bitmap.width, bitmap.rows, {}};
    out.coverage.resize(static_cast<usize>(bitmap.width) * bitmap.rows);
    for (u32 y = 0; y < bitmap.rows && bitmap.width > 0; ++y) {
        const auto* row = bitmap.buffer + static_cast<isize>(y) * bitmap.pitch;
        std::copy_n(row, bitmap.width, out.coverage.data() + static_cast<usize>(y) * bitmap.width);
    }
    return out;
}

ShapedRun TextShaper::shape_utf8(StrView utf8_text, bool rtl) const {
    ShapedRun out{};
    out.rtl = rtl;
    if (impl_->fonts.empty() || utf8_text.empty()) return out;

    const auto cps = decode_utf8(utf8_text);
    if (cps.empty()) return out;

    bool has_rtl = false;
    bool has_first_strong = false;
    bool first_strong_rtl = false;
    for (const DecodedCodepoint& d : cps) {
        const DirClass dc = classify_codepoint(d.cp);
        if (dc == DirClass::Rtl) {
            has_rtl = true;
            if (!has_first_strong) {
                has_first_strong = true;
                first_strong_rtl = true;
            }
        } else if (dc == DirClass::Ltr) {
            if (!has_first_strong) {
                has_first_strong = true;
                first_strong_rtl = false;
            }
        }
    }

    const bool effective_rtl = rtl || has_rtl;
    const bool base_rtl = rtl || first_strong_rtl;
    out.rtl = effective_rtl;

    const usize n = cps.size();
    std::vector<u32> cp_font(n, 0u);
    std::vector<u8> cp_rtl(n, static_cast<u8>(base_rtl ? 1u : 0u));
    std::vector<u8> cp_resolved(n, 0u);

    for (usize i = 0; i < n; ++i) {
        const DirClass dc = classify_codepoint(cps[i].cp);
        if (dc == DirClass::Neutral) continue;
        cp_font[i] = impl_->find_font_for(cps[i].cp);
        if (dc == DirClass::Rtl) {
            cp_rtl[i] = 1u;
        } else {
            cp_rtl[i] = (rtl && !has_rtl) ? 1u : 0u;
        }
        cp_resolved[i] = 1u;
    }

    // Resolve neutral punctuation/spaces against adjacent strong runs so ligatures and bidi boundaries stay intact.
    for (usize i = 0; i < n; ++i) {
        if (cp_resolved[i] != 0u) continue;
        Opt<usize> prev_idx;
        if (i > 0u) {
            for (usize p = i; p > 0u; --p) {
                if (cp_resolved[p - 1u] != 0u) {
                    prev_idx = p - 1u;
                    break;
                }
            }
        }
        Opt<usize> next_idx;
        for (usize j = i + 1u; j < n; ++j) {
            if (cp_resolved[j] != 0u) {
                next_idx = j;
                break;
            }
        }

        u8 resolved_dir = static_cast<u8>(base_rtl ? 1u : 0u);
        Opt<usize> preferred_neighbor;
        if (prev_idx && next_idx) {
            if (cp_rtl[*prev_idx] == cp_rtl[*next_idx]) {
                resolved_dir = cp_rtl[*prev_idx];
                preferred_neighbor = prev_idx;
            } else {
                resolved_dir = static_cast<u8>(base_rtl ? 1u : 0u);
                preferred_neighbor = (resolved_dir == cp_rtl[*next_idx]) ? next_idx : prev_idx;
            }
        } else if (prev_idx) {
            resolved_dir = cp_rtl[*prev_idx];
            preferred_neighbor = prev_idx;
        } else if (next_idx) {
            resolved_dir = cp_rtl[*next_idx];
            preferred_neighbor = next_idx;
        }

        cp_rtl[i] = resolved_dir;
        const u32 cp = cps[i].cp;
        const bool is_joiner = (cp == 0x200Cu || cp == 0x200Du);
        if (preferred_neighbor && (is_joiner || impl_->font_supports(cp_font[*preferred_neighbor], cp))) {
            cp_font[i] = cp_font[*preferred_neighbor];
        } else {
            cp_font[i] = impl_->find_font_for(cp);
        }
        cp_resolved[i] = 1u;
    }

    std::vector<ScriptRun> runs;
    for (usize i = 0; i < n; ++i) {
        const u32 font_idx = cp_font[i];
        const bool run_rtl = cp_rtl[i] != 0u;
        if (!runs.empty() && runs.back().font_index == font_idx && runs.back().rtl == run_rtl) {
            runs.back().byte_len += cps[i].length;
        } else {
            runs.push_back(ScriptRun{cps[i].offset, cps[i].length, font_idx, run_rtl});
        }
    }

    if (base_rtl && runs.size() > 1u) {
        std::ranges::reverse(runs);
    }

    hb_buffer_t* buf = hb_buffer_create();
    for (const ScriptRun& run : runs) {
        const auto& font = impl_->fonts[run.font_index];
        if (font.hb_font == nullptr) continue;

        hb_buffer_clear_contents(buf);
        hb_buffer_add_utf8(buf, utf8_text.data(), static_cast<int>(utf8_text.size()),
                           static_cast<unsigned int>(run.byte_start), static_cast<int>(run.byte_len));
        hb_buffer_guess_segment_properties(buf);
        hb_buffer_set_direction(buf, run.rtl ? HB_DIRECTION_RTL : HB_DIRECTION_LTR);

        hb_shape(font.hb_font, buf, nullptr, 0);

        unsigned int glyph_count = 0;
        const hb_glyph_info_t* infos = hb_buffer_get_glyph_infos(buf, &glyph_count);
        const hb_glyph_position_t* pos = hb_buffer_get_glyph_positions(buf, &glyph_count);

        out.glyphs.reserve(out.glyphs.size() + glyph_count);
        for (unsigned int i = 0; i < glyph_count; ++i) {
            ShapedGlyph g{};
            g.glyph_id = infos[i].codepoint;
            g.cluster = infos[i].cluster;
            g.x_advance = static_cast<f32>(pos[i].x_advance) / 64.0f;
            g.y_advance = static_cast<f32>(pos[i].y_advance) / 64.0f;
            g.x_offset = static_cast<f32>(pos[i].x_offset) / 64.0f;
            g.y_offset = static_cast<f32>(pos[i].y_offset) / 64.0f;
            g.font_index = run.font_index;

            hb_glyph_extents_t ext{};
            if (hb_font_get_glyph_extents(font.hb_font, g.glyph_id, &ext) != 0) {
                g.sdf_width = std::abs(static_cast<f32>(ext.width) / 64.0f);
                g.sdf_height = std::abs(static_cast<f32>(ext.height) / 64.0f);
            }

            out.total_advance_x += g.x_advance;
            out.glyphs.push_back(g);
        }
    }

    hb_buffer_destroy(buf);
    return out;
}

} // namespace engine::client
