#include <engine/core/quad_geometry.hpp>

#include "overlay_rml_internal.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <utility>

#if defined(ENGINE_HAS_RMLUI)

namespace client::internal {

namespace {

constexpr core::f32 kFontUnderlinePosRatio = 0.12f;
constexpr core::f32 kFontUnderlineThicknessRatio = 0.06f;
constexpr core::f32 kFallbackAdvanceRatio = 0.60f;
constexpr core::i32 kMaxAtlasSize = 1024;
constexpr core::u32 kFallbackBitmapW = 5u;
constexpr core::u32 kFallbackBitmapH = 7u;
constexpr core::u8 kAsciiPrintableMin = 32u;
constexpr core::u8 kAsciiPrintableMax = 126u;
constexpr core::u8 kFallbackBorderMask = 0x11u;
constexpr core::u8 kFallbackCapRowMask = 0x0Eu;
constexpr core::u8 kFallbackInnerBitsMask = 0x07u;
constexpr core::u8 kFallbackSeedShiftA = 2u;
constexpr core::u8 kFallbackSeedShiftB = 4u;

// Deterministic 5x7 fallback glyph stroke mask so headless builds without a TTF still emit
// real non-uniform glyph textures with per-glyph UVs rather than 1x1 white boxes.
[[nodiscard]] std::array<core::u8, kFallbackBitmapH> FallbackGlyphRows(core::u8 codepoint) noexcept {
    if (codepoint <= kAsciiPrintableMin || codepoint > kAsciiPrintableMax) {
        return {0u, 0u, 0u, 0u, 0u, 0u, 0u};
    }
    const auto seed = static_cast<core::u8>(codepoint - kAsciiPrintableMin);
    const auto mid_bar = static_cast<core::u8>(kFallbackBorderMask | ((seed & kFallbackInnerBitsMask) << 1u));
    const auto inner_a =
        static_cast<core::u8>(kFallbackBorderMask | (((seed >> kFallbackSeedShiftA) & kFallbackInnerBitsMask) << 1u));
    const auto inner_b =
        static_cast<core::u8>(kFallbackBorderMask | (((seed >> kFallbackSeedShiftB) & kFallbackInnerBitsMask) << 1u));
    return {kFallbackCapRowMask, inner_a, mid_bar, inner_b, mid_bar, inner_a, kFallbackCapRowMask};
}

[[nodiscard]] GlyphBitmap RasterizeFallbackGlyph(core::u8 ch, core::i32 size_px) {
    const core::u32 scale = static_cast<core::u32>(std::max(1, size_px / static_cast<core::i32>(kFallbackBitmapH)));
    const core::u32 w = kFallbackBitmapW * scale;
    const core::u32 h = kFallbackBitmapH * scale;
    GlyphBitmap out{.left = 0, .top = static_cast<core::i32>(h), .width = w, .height = h, .coverage = {}};
    out.coverage.assign(static_cast<core::usize>(w) * h, 0u);
    const auto rows = FallbackGlyphRows(ch);
    for (core::u32 gy = 0u; gy < kFallbackBitmapH; ++gy) {
        for (core::u32 gx = 0u; gx < kFallbackBitmapW; ++gx) {
            if ((rows[gy] & (1u << (kFallbackBitmapW - 1u - gx))) == 0u) continue;
            for (core::u32 sy = 0u; sy < scale; ++sy) {
                for (core::u32 sx = 0u; sx < scale; ++sx) {
                    const core::usize idx =
                        (static_cast<core::usize>((gy * scale) + sy) * w) + static_cast<core::usize>((gx * scale) + sx);
                    out.coverage[idx] = kWhiteChannel;
                }
            }
        }
    }
    return out;
}

} // namespace

RmlGlyphAtlas::RmlGlyphAtlas() {
    Reset();
}

void RmlGlyphAtlas::Reset() {
    m_render_textures.clear();
    m_width = kInitialAtlasSize;
    m_height = kInitialAtlasSize;
    m_cursor_x = kAtlasGlyphPad;
    m_cursor_y = kAtlasGlyphPad;
    m_shelf_height = 0;
    m_rgba.assign(static_cast<core::usize>(m_width) * static_cast<core::usize>(m_height) * kRgbaStride, 0u);
    m_glyphs.clear();
    m_version = 1;
}

void RmlGlyphAtlas::ReleaseAllTextures() noexcept {
    m_render_textures.clear();
}

void RmlGlyphAtlas::PurgeRetiredTextures(Rml::RenderManager& render_manager) noexcept {
    if (const auto it = m_render_textures.find(&render_manager); it != m_render_textures.end()) {
        it->second.retired.clear();
    }
}

const PackedGlyph* RmlGlyphAtlas::Find(const GlyphKey& key) const noexcept {
    const auto it = m_glyphs.find(key);
    return it == m_glyphs.end() ? nullptr : &it->second;
}

const PackedGlyph* RmlGlyphAtlas::Insert(const GlyphKey& key, const GlyphBitmap& bitmap) {
    const auto gw = static_cast<core::i32>(bitmap.width);
    const auto gh = static_cast<core::i32>(bitmap.height);
    if (gw <= 0 || gh <= 0 || bitmap.coverage.size() < static_cast<core::usize>(gw) * static_cast<core::usize>(gh)) {
        const auto [it, _] = m_glyphs.emplace(key, PackedGlyph{0, 0, 0u, 0u, bitmap.left, bitmap.top});
        return &it->second;
    }
    if (!ReserveShelfSlot(gw, gh)) return nullptr;

    const core::i32 dst_x = m_cursor_x;
    const core::i32 dst_y = m_cursor_y;
    m_cursor_x += gw + kAtlasGlyphPad;
    m_shelf_height = std::max(m_shelf_height, gh);
    BlitPremultipliedCoverage(dst_x, dst_y, gw, gh, bitmap.coverage);

    ++m_version;
    const auto [it, _] =
        m_glyphs.emplace(key, PackedGlyph{dst_x, dst_y, bitmap.width, bitmap.height, bitmap.left, bitmap.top});
    return &it->second;
}

Rml::Texture RmlGlyphAtlas::ResolveTexture(Rml::RenderManager& render_manager) {
    auto& slot = m_render_textures[&render_manager];
    if (!slot.current || (slot.materialized && slot.version != m_version)) {
        if (slot.current) slot.retired.push_back(std::move(slot.current));
        RmlGlyphAtlas* self = this;
        Rml::RenderManager* rm_ptr = &render_manager;
        slot.materialized = false;
        slot.version = m_version;
        slot.current =
            render_manager.MakeCallbackTexture([self, rm_ptr](const Rml::CallbackTextureInterface& iface) -> bool {
                if (const auto it = self->m_render_textures.find(rm_ptr); it != self->m_render_textures.end()) {
                    it->second.materialized = true;
                    it->second.version = self->m_version;
                }
                const Rml::Span<const Rml::byte> bytes{
                    reinterpret_cast<const Rml::byte*>(self->m_rgba.data()),
                    self->m_rgba.size(),
                };
                return iface.GenerateTexture(bytes, Rml::Vector2i{self->m_width, self->m_height});
            });
    }
    return Rml::Texture(slot.current);
}

bool RmlGlyphAtlas::GrowAtlas() {
    const core::i32 next_w = std::min(m_width * 2, kMaxAtlasSize);
    const core::i32 next_h = std::min(m_height * 2, kMaxAtlasSize);
    if (next_w == m_width && next_h == m_height) return false;

    std::vector<core::u8> next_rgba(static_cast<core::usize>(next_w) * static_cast<core::usize>(next_h) * kRgbaStride,
                                    0u);
    const core::usize old_row_bytes = static_cast<core::usize>(m_width) * kRgbaStride;
    const core::usize new_row_bytes = static_cast<core::usize>(next_w) * kRgbaStride;
    for (core::i32 y = 0; y < m_height; ++y) {
        std::memcpy(next_rgba.data() + (static_cast<core::usize>(y) * new_row_bytes),
                    m_rgba.data() + (static_cast<core::usize>(y) * old_row_bytes), old_row_bytes);
    }
    m_width = next_w;
    m_height = next_h;
    m_rgba = std::move(next_rgba);
    return true;
}

bool RmlGlyphAtlas::ReserveShelfSlot(core::i32 gw, core::i32 gh) {
    while (true) {
        if (m_cursor_x + gw + kAtlasGlyphPad > m_width) {
            m_cursor_x = kAtlasGlyphPad;
            m_cursor_y += m_shelf_height + kAtlasGlyphPad;
            m_shelf_height = 0;
        }
        if (m_cursor_y + gh + kAtlasGlyphPad <= m_height && m_cursor_x + gw + kAtlasGlyphPad <= m_width) return true;
        if (!GrowAtlas()) return false;
    }
}

void RmlGlyphAtlas::BlitPremultipliedCoverage(core::i32 dst_x, core::i32 dst_y, core::i32 gw, core::i32 gh,
                                              const std::vector<core::u8>& coverage) noexcept {
    for (core::i32 row = 0; row < gh; ++row) {
        for (core::i32 col = 0; col < gw; ++col) {
            const core::u8 cov = coverage[(static_cast<core::usize>(row) * static_cast<core::usize>(gw)) +
                                          static_cast<core::usize>(col)];
            const core::usize off = ((static_cast<core::usize>(dst_y + row) * static_cast<core::usize>(m_width)) +
                                     static_cast<core::usize>(dst_x + col)) *
                                    kRgbaStride;
            m_rgba[off] = m_rgba[off + 1u] = m_rgba[off + 2u] = m_rgba[off + kRgbaAlphaOffset] = cov;
        }
    }
}

bool RmlFontBackend::LoadFontFace(const Rml::String& file_name, int, bool fallback_face, Rml::Style::FontWeight) {
    if (file_name.empty()) return false;
    TextShaper probe{};
    FontSource source{.path = core::Str{file_name}, .bytes = {}};
    if (!probe.LoadFontFile(file_name, static_cast<core::u32>(kDefaultFontSizePx))) {
        core::Str raw{};
        if (m_file_loader.read == nullptr || !m_file_loader.read(m_file_loader.ctx, file_name, raw) || raw.empty()) {
            return false;
        }
        const auto span = core::ByteSpan{reinterpret_cast<const core::byte*>(raw.data()), raw.size()};
        if (!probe.LoadFontMemory(span, static_cast<core::u32>(kDefaultFontSizePx))) return false;
        source.bytes.assign(span.begin(), span.end());
    }
    if (!fallback_face || m_primary_font.path.empty()) {
        m_primary_font = std::move(source);
    } else if (std::ranges::find(m_fallback_fonts, source.path, &FontSource::path) == m_fallback_fonts.end()) {
        m_fallback_fonts.push_back(std::move(source));
    }
    for (auto& [handle, rec] : m_faces) {
        (void)handle;
        ConfigureFaceShaper(rec);
    }
    return true;
}

Rml::FontFaceHandle RmlFontBackend::GetFontFaceHandle(const Rml::String&, Rml::Style::FontStyle, Rml::Style::FontWeight,
                                                      int size) {
    const core::i32 clamped = std::clamp(size, kMinFontSizePx, kMaxFontSizePx);
    if (const auto existing = m_size_to_handle.find(clamped); existing != m_size_to_handle.end()) {
        return existing->second;
    }

    FaceRecord rec{};
    rec.size_px = clamped;
    rec.metrics.size = clamped;
    rec.metrics.ascent = static_cast<core::f32>(clamped) * kFontAscentRatio;
    rec.metrics.descent = static_cast<core::f32>(clamped) * kFontDescentRatio;
    rec.metrics.line_spacing = static_cast<core::f32>(clamped) * kFontLineSpacingRatio;
    rec.metrics.x_height = static_cast<core::f32>(clamped) * kFontXHeightRatio;
    rec.metrics.underline_position = static_cast<core::f32>(clamped) * kFontUnderlinePosRatio;
    rec.metrics.underline_thickness = std::max(1.0f, static_cast<core::f32>(clamped) * kFontUnderlineThicknessRatio);
    ConfigureFaceShaper(rec);

    const auto handle = static_cast<Rml::FontFaceHandle>(m_next_face_id++);
    m_faces.emplace(handle, std::move(rec));
    m_size_to_handle.emplace(clamped, handle);
    return handle;
}

const Rml::FontMetrics& RmlFontBackend::GetFontMetrics(Rml::FontFaceHandle handle) {
    const auto it = m_faces.find(handle);
    return it != m_faces.end() ? it->second.metrics : m_default_metrics;
}

int RmlFontBackend::GetStringWidth(Rml::FontFaceHandle handle, Rml::StringView string, const Rml::TextShapingContext&,
                                   Rml::Character) {
    const auto it = m_faces.find(handle);
    const core::i32 size_px = it != m_faces.end() ? it->second.size_px : kDefaultFontSizePx;
    return MeasureUtf8(core::StrView{string.begin(), string.size()}, size_px);
}

int RmlFontBackend::GenerateString(Rml::RenderManager& render_manager, Rml::FontFaceHandle face_handle,
                                   Rml::FontEffectsHandle, Rml::StringView string, Rml::Vector2f position,
                                   Rml::ColourbPremultiplied colour, float, const Rml::TextShapingContext&,
                                   Rml::TexturedMeshList& mesh_list) {
    const core::StrView text{string.begin(), string.size()};
    if (text.empty()) return 0;

    auto it = m_faces.find(face_handle);
    const core::i32 size_px = it != m_faces.end() ? it->second.size_px : kDefaultFontSizePx;
    Rml::Mesh mesh{};
    const core::i32 advance_px = (it != m_faces.end() && it->second.loaded_font && it->second.shaper)
                                     ? EmitShapedGlyphQuads(it->second, text, position, colour, mesh)
                                     : EmitFallbackGlyphQuads(size_px, text, position, colour, mesh);
    if (mesh.vertices.empty()) return advance_px;

    mesh_list.push_back(Rml::TexturedMesh{std::move(mesh), m_atlas.ResolveTexture(render_manager)});
    return advance_px;
}

int RmlFontBackend::GetVersion(Rml::FontFaceHandle) {
    return m_atlas.Version();
}

void RmlFontBackend::ReleaseFontResources() {
    m_atlas.ReleaseAllTextures();
    m_faces.clear();
    m_size_to_handle.clear();
}

void RmlFontBackend::PurgeRetiredTextures(Rml::RenderManager& render_manager) noexcept {
    m_atlas.PurgeRetiredTextures(render_manager);
}

void RmlFontBackend::Reset() {
    m_file_loader = {};
    m_primary_font = {};
    m_fallback_fonts.clear();
    m_next_face_id = 1u;
    m_faces.clear();
    m_size_to_handle.clear();
    m_atlas.Reset();
}

core::i32 RmlFontBackend::MeasureUtf8(core::StrView text, core::i32 size_px) {
    if (text.empty()) return 0;
    if (!m_primary_font.path.empty() && !m_size_to_handle.contains(size_px)) {
        (void)GetFontFaceHandle({}, Rml::Style::FontStyle::Normal, Rml::Style::FontWeight::Normal, size_px);
    }
    if (const auto it = m_size_to_handle.find(size_px); it != m_size_to_handle.end()) {
        if (const auto face_it = m_faces.find(it->second);
            face_it != m_faces.end() && face_it->second.loaded_font && face_it->second.shaper) {
            const ShapedRun shaped = face_it->second.shaper->ShapeUtf8(text);
            if (shaped.total_advance_x > 0.0f) return static_cast<core::i32>(std::lround(shaped.total_advance_x));
        }
    }
    const core::f32 glyph_advance = static_cast<core::f32>(size_px) * kFallbackAdvanceRatio;
    return static_cast<core::i32>(std::lround(static_cast<core::f32>(text.size()) * glyph_advance));
}

void RmlFontBackend::ConfigureFaceShaper(FaceRecord& rec) {
    rec.loaded_font = false;
    if (m_primary_font.path.empty()) return;
    if (!rec.shaper) rec.shaper = std::make_unique<TextShaper>();
    const auto sz = static_cast<core::u32>(rec.size_px);
    const bool ok = m_primary_font.bytes.empty() ? rec.shaper->LoadFontFile(m_primary_font.path, sz)
                                                 : rec.shaper->LoadFontMemory(m_primary_font.bytes, sz);
    if (!ok) return;
    for (const FontSource& fb : m_fallback_fonts) {
        if (fb.bytes.empty()) {
            (void)rec.shaper->AddFallbackFont(fb.path);
        } else {
            (void)rec.shaper->AddFallbackFontMemory(fb.bytes);
        }
    }
    const FontMetrics fm = rec.shaper->Metrics();
    if (fm.ascent > 0.0f) rec.metrics.ascent = fm.ascent;
    if (fm.descent > 0.0f) rec.metrics.descent = fm.descent;
    if (fm.line_height > 0.0f) rec.metrics.line_spacing = fm.line_height;
    if (fm.x_height > 0.0f) rec.metrics.x_height = fm.x_height;
    rec.loaded_font = true;
}

void RmlFontBackend::AppendGlyphQuad(Rml::Mesh& mesh, const PackedGlyph& glyph, core::f32 x0, core::f32 y0,
                                     Rml::ColourbPremultiplied colour) const {
    if (glyph.width == 0u || glyph.height == 0u) return;
    const core::f32 inv_aw = 1.0f / static_cast<core::f32>(m_atlas.Width());
    const core::f32 inv_ah = 1.0f / static_cast<core::f32>(m_atlas.Height());
    const core::f32 u0 = static_cast<core::f32>(glyph.x) * inv_aw;
    const core::f32 v0 = static_cast<core::f32>(glyph.y) * inv_ah;
    const core::f32 u1 = static_cast<core::f32>(glyph.x + static_cast<core::i32>(glyph.width)) * inv_aw;
    const core::f32 v1 = static_cast<core::f32>(glyph.y + static_cast<core::i32>(glyph.height)) * inv_ah;
    const core::f32 x1 = x0 + static_cast<core::f32>(glyph.width);
    const core::f32 y1 = y0 + static_cast<core::f32>(glyph.height);
    const int base = static_cast<int>(mesh.vertices.size());
    mesh.vertices.push_back(Rml::Vertex{{x0, y0}, colour, {u0, v0}});
    mesh.vertices.push_back(Rml::Vertex{{x1, y0}, colour, {u1, v0}});
    mesh.vertices.push_back(Rml::Vertex{{x1, y1}, colour, {u1, v1}});
    mesh.vertices.push_back(Rml::Vertex{{x0, y1}, colour, {u0, v1}});
    for (const core::u16 offset : core::QuadTriangleIndices(core::QuadOrder::LoopCCW)) {
        mesh.indices.push_back(base + static_cast<int>(offset));
    }
}

core::i32 RmlFontBackend::EmitShapedGlyphQuads(FaceRecord& face, core::StrView text, Rml::Vector2f position,
                                               Rml::ColourbPremultiplied colour, Rml::Mesh& mesh) {
    const ShapedRun shaped = face.shaper->ShapeUtf8(text);
    core::f32 pen_x = position.x;
    core::f32 pen_y = position.y;
    for (const ShapedGlyph& g : shaped.glyphs) {
        const GlyphKey key{face.size_px, g.font_index, g.glyph_id, false};
        const PackedGlyph* packed = m_atlas.Find(key);
        if (packed == nullptr) {
            const auto raster = face.shaper->RasterizeGlyph(g.glyph_id, g.font_index);
            packed = m_atlas.Insert(key, raster.value_or(GlyphBitmap{}));
        }
        if (packed != nullptr && packed->width > 0u && packed->height > 0u) {
            const core::f32 gx = std::floor(pen_x + g.x_offset + static_cast<core::f32>(packed->bearing_x));
            const core::f32 gy = std::floor(pen_y - g.y_offset - static_cast<core::f32>(packed->bearing_y));
            AppendGlyphQuad(mesh, *packed, gx, gy, colour);
        }
        pen_x += g.x_advance;
        pen_y -= g.y_advance;
    }
    return static_cast<core::i32>(std::lround(shaped.total_advance_x));
}

core::i32 RmlFontBackend::EmitFallbackGlyphQuads(core::i32 size_px, core::StrView text, Rml::Vector2f position,
                                                 Rml::ColourbPremultiplied colour, Rml::Mesh& mesh) {
    const core::f32 advance = static_cast<core::f32>(size_px) * kFallbackAdvanceRatio;
    core::f32 pen_x = position.x;
    for (const core::c8 raw_ch : text) {
        const auto ch = static_cast<core::u8>(raw_ch);
        if (ch > kAsciiPrintableMin) {
            const GlyphKey key{size_px, 0u, static_cast<core::u32>(ch), true};
            const PackedGlyph* packed = m_atlas.Find(key);
            if (packed == nullptr) packed = m_atlas.Insert(key, RasterizeFallbackGlyph(ch, size_px));
            if (packed != nullptr && packed->width > 0u && packed->height > 0u) {
                const core::f32 gy = position.y - static_cast<core::f32>(packed->bearing_y);
                AppendGlyphQuad(mesh, *packed, std::floor(pen_x), std::floor(gy), colour);
            }
        }
        pen_x += advance;
    }
    return static_cast<core::i32>(std::lround(pen_x - position.x));
}

} // namespace client::internal

#endif
