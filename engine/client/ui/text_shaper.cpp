#include <engine/client/ui/ui.hpp>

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

constexpr f32 kFreeTypeFixedUnit = 64.0f;
constexpr u32 kDefaultFontPixelSize = 24u;

void ShapeScriptRun(hb_buffer_t* buf, hb_font_t* hb_font, StrView utf8_text, const ScriptRun& run, ShapedRun& out) {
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
        g.x_advance = static_cast<f32>(pos[i].x_advance) / kFreeTypeFixedUnit;
        g.y_advance = static_cast<f32>(pos[i].y_advance) / kFreeTypeFixedUnit;
        g.x_offset = static_cast<f32>(pos[i].x_offset) / kFreeTypeFixedUnit;
        g.y_offset = static_cast<f32>(pos[i].y_offset) / kFreeTypeFixedUnit;
        g.font_index = run.font_index;

        hb_glyph_extents_t ext{};
        if (hb_font_get_glyph_extents(hb_font, g.glyph_id, &ext) != 0) {
            g.sdf_width = std::abs(static_cast<f32>(ext.width) / kFreeTypeFixedUnit);
            g.sdf_height = std::abs(static_cast<f32>(ext.height) / kFreeTypeFixedUnit);
        }

        out.total_advance_x += g.x_advance;
        out.glyphs.push_back(g);
    }
}

template <typename ImplT>
void ResolveCodepointRuns(const ImplT& impl, const std::vector<DecodedCodepoint>& cps, bool rtl, bool has_rtl,
                          u8 base_dir, std::vector<u32>& cp_font, std::vector<u8>& cp_rtl) {
    const usize n = cps.size();
    std::vector<u8> cp_resolved(n, 0u);
    for (usize i = 0; i < n; ++i) {
        const DirClass dc = detail::ClassifyCodepoint(cps[i].cp);
        if (dc == DirClass::Neutral) continue;
        cp_font[i] = impl.FindFontFor(cps[i].cp);
        cp_rtl[i] = (dc == DirClass::Rtl || (rtl && !has_rtl)) ? 1u : 0u;
        cp_resolved[i] = 1u;
    }

    // Resolve neutral punctuation/spaces against adjacent strong runs so ligatures and bidi boundaries stay intact.
    for (usize i = 0; i < n; ++i) {
        if (cp_resolved[i] != 0u) continue;
        Opt<usize> preferred_neighbor;
        detail::ResolveNeutralDirection(cp_rtl, detail::FindPrevResolved(cp_resolved, i),
                                        detail::FindNextResolved(cp_resolved, i), base_dir, cp_rtl[i],
                                        preferred_neighbor);

        const u32 cp = cps[i].cp;
        const bool is_joiner = (cp == 0x200Cu || cp == 0x200Du);
        const bool reuse_neighbor =
            preferred_neighbor && (is_joiner || impl.FontSupports(cp_font[*preferred_neighbor], cp));
        cp_font[i] = reuse_neighbor ? cp_font[*preferred_neighbor] : impl.FindFontFor(cp);
        cp_resolved[i] = 1u;
    }
}

[[nodiscard]] FontMetrics ComputeFontMetrics(FT_Face face, u32 pixel_size) noexcept {
    constexpr f32 kDefaultAscentRatio = 0.80f;
    constexpr f32 kDefaultDescentRatio = 0.20f;
    constexpr f32 kDefaultLineHeightRatio = 1.25f;
    constexpr f32 kDefaultXHeightRatio = 0.50f;
    const f32 px = static_cast<f32>(std::max(1u, pixel_size));
    FontMetrics out{
        .ascent = px * kDefaultAscentRatio,
        .descent = px * kDefaultDescentRatio,
        .line_height = px * kDefaultLineHeightRatio,
        .x_height = px * kDefaultXHeightRatio,
    };
    if (face != nullptr && face->size != nullptr) {
        const FT_Size_Metrics& sm = face->size->metrics;
        const f32 asc = static_cast<f32>(sm.ascender) / kFreeTypeFixedUnit;
        const f32 desc = static_cast<f32>(-sm.descender) / kFreeTypeFixedUnit;
        const f32 height = static_cast<f32>(sm.height) / kFreeTypeFixedUnit;
        if (asc > 0.0f) out.ascent = asc;
        if (desc > 0.0f) out.descent = desc;
        if (height > 0.0f) out.line_height = height;
        const FT_UInt x_idx = FT_Get_Char_Index(face, static_cast<FT_ULong>('x'));
        if (x_idx != 0u && FT_Load_Glyph(face, x_idx, FT_LOAD_NO_BITMAP) == 0) {
            const f32 xh = static_cast<f32>(face->glyph->metrics.height) / kFreeTypeFixedUnit;
            if (xh > 0.0f) out.x_height = xh;
        }
    }
    return out;
}

} // namespace

// --- TextShaper (HarfBuzz + FreeType2) ---

struct TextShaper::Impl {
    struct FontEntry {
        FT_Face ft_face = nullptr;
        hb_font_t* hb_font = nullptr;
        std::vector<core::byte> owned_bytes{};
    };

    FT_Library ft_lib = nullptr;
    std::vector<FontEntry> fonts;
    u32 pixel_size = kDefaultFontPixelSizePx;
    FontMetrics cached_metrics{};
    mutable hb_buffer_t* hb_buf = nullptr;
    mutable std::vector<u32> scratch_cp_font{};
    mutable std::vector<u8> scratch_cp_rtl{};

    Impl() {
        (void)FT_Init_FreeType(&ft_lib);
        RefreshMetrics();
    }

    void RefreshMetrics() noexcept {
        cached_metrics = ComputeFontMetrics(fonts.empty() ? nullptr : fonts.front().ft_face, pixel_size);
    }

    void ClearFonts() noexcept {
        for (FontEntry& entry : fonts) {
            if (entry.hb_font != nullptr) {
                hb_font_destroy(entry.hb_font);
                entry.hb_font = nullptr;
            }
            if (entry.ft_face != nullptr) {
                FT_Done_Face(entry.ft_face);
                entry.ft_face = nullptr;
            }
            entry.owned_bytes.clear();
        }
        fonts.clear();
        RefreshMetrics();
    }

    [[nodiscard]] bool FinishFace(FT_Face face, std::vector<core::byte> owned_bytes) {
        if (FT_Set_Pixel_Sizes(face, 0, pixel_size) != 0) {
            FT_Done_Face(face);
            return false;
        }
        hb_font_t* hb = hb_ft_font_create_referenced(face);
        if (hb == nullptr) {
            FT_Done_Face(face);
            return false;
        }
        fonts.push_back(FontEntry{face, hb, std::move(owned_bytes)});
        if (fonts.size() == 1u) RefreshMetrics();
        return true;
    }

    [[nodiscard]] bool AppendFont(StrView ttf_path) {
        if (ft_lib == nullptr || ttf_path.empty()) return false;
        const Str path_str(ttf_path);
        FT_Face face = nullptr;
        if (FT_New_Face(ft_lib, path_str.c_str(), 0, &face) != 0) {
            return false;
        }
        return FinishFace(face, {});
    }

    [[nodiscard]] bool AppendFontMemory(core::ByteSpan font_bytes) {
        if (ft_lib == nullptr || font_bytes.empty()) return false;
        std::vector<core::byte> copy(font_bytes.begin(), font_bytes.end());
        FT_Face face = nullptr;
        const auto* raw = reinterpret_cast<const FT_Byte*>(copy.data());
        if (FT_New_Memory_Face(ft_lib, raw, static_cast<FT_Long>(copy.size()), 0, &face) != 0) {
            return false;
        }
        return FinishFace(face, std::move(copy));
    }

    [[nodiscard]] bool FontSupports(u32 font_index, u32 cp) const noexcept {
        return font_index < fonts.size() && fonts[font_index].ft_face != nullptr &&
               FT_Get_Char_Index(fonts[font_index].ft_face, cp) != 0u;
    }

    [[nodiscard]] u32 FindFontFor(u32 cp) const noexcept {
        for (u32 i = 0; i < static_cast<u32>(fonts.size()); ++i) {
            if (FontSupports(i, cp)) return i;
        }
        return 0u;
    }

    ~Impl() {
        if (hb_buf != nullptr) {
            hb_buffer_destroy(hb_buf);
            hb_buf = nullptr;
        }
        ClearFonts();
        if (ft_lib != nullptr) {
            FT_Done_FreeType(ft_lib);
            ft_lib = nullptr;
        }
    }
};

TextShaper::TextShaper() : m_impl(std::make_unique<Impl>()) {}

TextShaper::~TextShaper() = default;

bool TextShaper::LoadFontFile(StrView ttf_path, u32 pixel_size) {
    if (m_impl->ft_lib == nullptr || ttf_path.empty()) return false;
    m_impl->pixel_size = pixel_size;
    m_impl->ClearFonts();
    return m_impl->AppendFont(ttf_path);
}

bool TextShaper::LoadFontMemory(core::ByteSpan font_bytes, u32 pixel_size) {
    if (m_impl->ft_lib == nullptr || font_bytes.empty()) return false;
    m_impl->pixel_size = pixel_size;
    m_impl->ClearFonts();
    return m_impl->AppendFontMemory(font_bytes);
}

bool TextShaper::AddFallbackFont(StrView ttf_path) {
    return m_impl->AppendFont(ttf_path);
}

bool TextShaper::AddFallbackFontMemory(core::ByteSpan font_bytes) {
    return m_impl->AppendFontMemory(font_bytes);
}

FontMetrics TextShaper::Metrics() const noexcept {
    return m_impl->cached_metrics;
}

Opt<GlyphBitmap> TextShaper::RasterizeGlyph(u32 glyph_id, u32 font_index) const {
    if (font_index >= m_impl->fonts.size()) return std::nullopt;
    FT_Face face = m_impl->fonts[font_index].ft_face;
    if (face == nullptr ||
        FT_Load_Glyph(face, glyph_id, FT_LOAD_RENDER | FT_LOAD_NO_BITMAP | FT_LOAD_TARGET_NORMAL) != 0) {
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

ShapedRun TextShaper::ShapeUtf8(StrView utf8_text, bool rtl) const {
    ShapedRun out{};
    out.rtl = rtl;
    if (m_impl->fonts.empty() || utf8_text.empty()) return out;

    const auto cps = detail::DecodeUtf8(utf8_text);
    if (cps.empty()) return out;

    const BidiSummary bidi = detail::AnalyzeBidi(cps);
    const bool base_rtl = rtl || bidi.first_strong_rtl;
    const u8 base_dir = static_cast<u8>(base_rtl ? 1u : 0u);
    out.rtl = rtl || bidi.has_rtl;

    m_impl->scratch_cp_font.assign(cps.size(), 0u);
    m_impl->scratch_cp_rtl.assign(cps.size(), base_dir);
    ResolveCodepointRuns(*m_impl, cps, rtl, bidi.has_rtl, base_dir, m_impl->scratch_cp_font, m_impl->scratch_cp_rtl);

    const auto runs = detail::BuildScriptRuns(cps, m_impl->scratch_cp_font, m_impl->scratch_cp_rtl, base_rtl);
    if (m_impl->hb_buf == nullptr) m_impl->hb_buf = hb_buffer_create();
    for (const ScriptRun& run : runs) {
        hb_font_t* hb_font = m_impl->fonts[run.font_index].hb_font;
        if (hb_font != nullptr) ShapeScriptRun(m_impl->hb_buf, hb_font, utf8_text, run, out);
    }
    return out;
}

} // namespace client
