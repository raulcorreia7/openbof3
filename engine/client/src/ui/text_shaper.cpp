#include <engine/client/ui.hpp>

#include "text_bidi.hpp"

#include <algorithm>
#include <cmath>
#include <ft2build.h>
#include FT_FREETYPE_H
#include <hb-ft.h>
#include <hb.h>

namespace client {

namespace {

using detail::BidiSummary;
using detail::DecodedCodepoint;
using detail::DirClass;
using detail::ScriptRun;

void shape_script_run(hb_buffer_t* buf, hb_font_t* hb_font, StrView utf8_text, const ScriptRun& run, ShapedRun& out) {
    hb_buffer_clear_contents(buf);
    hb_buffer_add_utf8(buf, utf8_text.data(), static_cast<int>(utf8_text.size()),
                       static_cast<unsigned int>(run.byte_start), static_cast<int>(run.byte_len));
    hb_buffer_guess_segment_properties(buf);
    hb_buffer_set_direction(buf, run.rtl ? HB_DIRECTION_RTL : HB_DIRECTION_LTR);
    hb_shape(hb_font, buf, nullptr, 0);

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
        if (hb_font_get_glyph_extents(hb_font, g.glyph_id, &ext) != 0) {
            g.sdf_width = std::abs(static_cast<f32>(ext.width) / 64.0f);
            g.sdf_height = std::abs(static_cast<f32>(ext.height) / 64.0f);
        }

        out.total_advance_x += g.x_advance;
        out.glyphs.push_back(g);
    }
}

template <typename ImplT>
void resolve_codepoint_runs(const ImplT& impl, const std::vector<DecodedCodepoint>& cps, bool rtl, bool has_rtl,
                            u8 base_dir, std::vector<u32>& cp_font, std::vector<u8>& cp_rtl) {
    const usize n = cps.size();
    std::vector<u8> cp_resolved(n, 0u);
    for (usize i = 0; i < n; ++i) {
        const DirClass dc = detail::classify_codepoint(cps[i].cp);
        if (dc == DirClass::Neutral) continue;
        cp_font[i] = impl.find_font_for(cps[i].cp);
        cp_rtl[i] = (dc == DirClass::Rtl || (rtl && !has_rtl)) ? 1u : 0u;
        cp_resolved[i] = 1u;
    }

    // Resolve neutral punctuation/spaces against adjacent strong runs so ligatures and bidi boundaries stay intact.
    for (usize i = 0; i < n; ++i) {
        if (cp_resolved[i] != 0u) continue;
        Opt<usize> preferred_neighbor;
        detail::resolve_neutral_direction(cp_rtl, detail::find_prev_resolved(cp_resolved, i),
                                          detail::find_next_resolved(cp_resolved, i), base_dir, cp_rtl[i],
                                          preferred_neighbor);

        const u32 cp = cps[i].cp;
        const bool is_joiner = (cp == 0x200Cu || cp == 0x200Du);
        const bool reuse_neighbor =
            preferred_neighbor && (is_joiner || impl.font_supports(cp_font[*preferred_neighbor], cp));
        cp_font[i] = reuse_neighbor ? cp_font[*preferred_neighbor] : impl.find_font_for(cp);
        cp_resolved[i] = 1u;
    }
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

    const auto cps = detail::decode_utf8(utf8_text);
    if (cps.empty()) return out;

    const BidiSummary bidi = detail::analyze_bidi(cps);
    const bool base_rtl = rtl || bidi.first_strong_rtl;
    const u8 base_dir = static_cast<u8>(base_rtl ? 1u : 0u);
    out.rtl = rtl || bidi.has_rtl;

    std::vector<u32> cp_font(cps.size(), 0u);
    std::vector<u8> cp_rtl(cps.size(), base_dir);
    resolve_codepoint_runs(*impl_, cps, rtl, bidi.has_rtl, base_dir, cp_font, cp_rtl);

    const auto runs = detail::build_script_runs(cps, cp_font, cp_rtl, base_rtl);
    hb_buffer_t* buf = hb_buffer_create();
    for (const ScriptRun& run : runs) {
        hb_font_t* hb_font = impl_->fonts[run.font_index].hb_font;
        if (hb_font != nullptr) shape_script_run(buf, hb_font, utf8_text, run, out);
    }
    hb_buffer_destroy(buf);
    return out;
}

} // namespace client
