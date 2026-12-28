#include <engine/client/ui/overlay_host.hpp>
#include <engine/client/ui/ui.hpp>
#include <engine/core/log/log.hpp>
#include <engine/platform/system_fonts.hpp>
#include <engine/sim/host_bridge.hpp>

#include <algorithm>
#include <ankerl/unordered_dense.h>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstring>
#include <filesystem>
#include <mutex>
#include <utility>

#if defined(ENGINE_HAS_RMLUI)
  #include <RmlUi/Core.h>
#endif

namespace client {

namespace internal {

constexpr core::u8 kWhiteChannel = 255u;
constexpr core::f32 kInvByte = 1.0f / 255.0f;
constexpr core::usize kRgbaStride = 4u;
constexpr core::usize kRgbaAlphaOffset = 3u;
constexpr long kMaxChannelLong = 255L;
constexpr core::usize kVerticesPerTriangle = 3u;
constexpr core::usize kMaxClippedVerts = 8u;
constexpr core::i32 kDefaultFontSizePx = 16;
constexpr core::i32 kMinFontSizePx = 6;
constexpr core::i32 kMaxFontSizePx = 256;
constexpr core::f32 kFontAscentRatio = 0.80f;
constexpr core::f32 kFontDescentRatio = 0.20f;
constexpr core::f32 kFontLineSpacingRatio = 1.25f;
constexpr core::f32 kFontXHeightRatio = 0.50f;
constexpr core::f32 kFontUnderlinePosRatio = 0.12f;
constexpr core::f32 kFontUnderlineThicknessRatio = 0.06f;
constexpr core::f32 kFallbackAdvanceRatio = 0.60f;
constexpr core::i32 kInitialAtlasSize = 256;
constexpr core::i32 kMaxAtlasSize = 1024;
constexpr core::i32 kAtlasGlyphPad = 1;
constexpr core::u32 kFallbackBitmapW = 5u;
constexpr core::u32 kFallbackBitmapH = 7u;
constexpr core::u8 kAsciiPrintableMin = 32u;
constexpr core::u8 kAsciiPrintableMax = 126u;
constexpr int kQuadBottomLeftIndex = 3;

struct ClipVertex {
    core::f32 x = 0.0f;
    core::f32 y = 0.0f;
    core::f32 u = 0.0f;
    core::f32 v = 0.0f;
    core::Vec4 rgba{1.0f, 1.0f, 1.0f, 1.0f};
};

[[nodiscard]] core::Vec4 UnpremultiplyVertexColor(const OverlayVertex& v) noexcept {
    const core::f32 a = static_cast<core::f32>(v.a) * kInvByte;
    if (a <= 0.0f) return core::Vec4{0.0f, 0.0f, 0.0f, 0.0f};
    const core::f32 inv_a = 1.0f / a;
    return core::Vec4{
        std::min(1.0f, (static_cast<core::f32>(v.r) * kInvByte) * inv_a),
        std::min(1.0f, (static_cast<core::f32>(v.g) * kInvByte) * inv_a),
        std::min(1.0f, (static_cast<core::f32>(v.b) * kInvByte) * inv_a),
        a,
    };
}

[[nodiscard]] ClipVertex LerpClipVertex(const ClipVertex& a, const ClipVertex& b, core::f32 t) noexcept {
    return ClipVertex{
        .x = a.x + ((b.x - a.x) * t),
        .y = a.y + ((b.y - a.y) * t),
        .u = a.u + ((b.u - a.u) * t),
        .v = a.v + ((b.v - a.v) * t),
        .rgba = a.rgba + ((b.rgba - a.rgba) * t),
    };
}

template <class SignedDistFn>
[[nodiscard]] core::usize ClipPolygonHalfPlane(const std::array<ClipVertex, kMaxClippedVerts>& in, core::usize in_count,
                                               std::array<ClipVertex, kMaxClippedVerts>& out,
                                               SignedDistFn signed_dist) noexcept {
    if (in_count < kVerticesPerTriangle) return 0u;
    core::usize out_count = 0u;
    for (core::usize i = 0u; i < in_count; ++i) {
        const ClipVertex& prev = in[(i + in_count - 1u) % in_count];
        const ClipVertex& curr = in[i];
        const core::f32 d_prev = signed_dist(prev);
        const core::f32 d_curr = signed_dist(curr);
        const bool prev_in = d_prev >= 0.0f;
        const bool curr_in = d_curr >= 0.0f;
        if (prev_in != curr_in) {
            const core::f32 denom = d_prev - d_curr;
            const core::f32 t = std::abs(denom) > 1e-6f ? std::clamp(d_prev / denom, 0.0f, 1.0f) : 0.0f;
            if (out_count < kMaxClippedVerts) out[out_count++] = LerpClipVertex(prev, curr, t);
        }
        if (curr_in && out_count < kMaxClippedVerts) {
            out[out_count++] = curr;
        }
    }
    return out_count;
}

struct ScissorRectF {
    core::f32 x0 = 0.0f;
    core::f32 y0 = 0.0f;
    core::f32 x1 = 0.0f;
    core::f32 y1 = 0.0f;
};

struct ClipTriangle {
    ClipVertex a{};
    ClipVertex b{};
    ClipVertex c{};
};

struct TriangleEmitContext {
    core::f32 inv_w = 1.0f;
    core::f32 inv_h = 1.0f;
    core::u32 tex_slot = 0u;
    core::f32 tex_w = 1.0f;
    core::f32 tex_h = 1.0f;
    core::u32 layer = 0u;
};

[[nodiscard]] core::usize ClipTriangleToScissor(const ClipTriangle& tri, const ScissorRectF& scissor,
                                                std::array<ClipVertex, kMaxClippedVerts>& out) noexcept {
    std::array<ClipVertex, kMaxClippedVerts> buf_a{tri.a, tri.b, tri.c};
    std::array<ClipVertex, kMaxClippedVerts> buf_b{};
    core::usize n = ClipPolygonHalfPlane(buf_a, kVerticesPerTriangle, buf_b,
                                         [&scissor](const ClipVertex& v) noexcept { return v.x - scissor.x0; });
    n = ClipPolygonHalfPlane(buf_b, n, buf_a, [&scissor](const ClipVertex& v) noexcept { return scissor.x1 - v.x; });
    n = ClipPolygonHalfPlane(buf_a, n, buf_b, [&scissor](const ClipVertex& v) noexcept { return v.y - scissor.y0; });
    n = ClipPolygonHalfPlane(buf_b, n, out, [&scissor](const ClipVertex& v) noexcept { return scissor.y1 - v.y; });
    return n;
}

void AppendUnpremultipliedImage(const OverlayTexture& tex, core::u32 layer, sim::RenderFrameOutput& out_frame) {
    sim::RenderImage img{};
    img.width = static_cast<core::u32>(std::max(0, tex.width));
    img.height = static_cast<core::u32>(std::max(0, tex.height));
    img.layer = layer;
    img.rgba.resize(tex.rgba.size());
    for (core::usize i = 0u; i + kRgbaAlphaOffset < tex.rgba.size(); i += kRgbaStride) {
        const core::u8 a = tex.rgba[i + kRgbaAlphaOffset];
        if (a == 0u) {
            img.rgba[i] = std::byte{0};
            img.rgba[i + 1u] = std::byte{0};
            img.rgba[i + 2u] = std::byte{0};
            img.rgba[i + kRgbaAlphaOffset] = std::byte{0};
        } else if (a == kWhiteChannel) {
            img.rgba[i] = static_cast<std::byte>(tex.rgba[i]);
            img.rgba[i + 1u] = static_cast<std::byte>(tex.rgba[i + 1u]);
            img.rgba[i + 2u] = static_cast<std::byte>(tex.rgba[i + 2u]);
            img.rgba[i + kRgbaAlphaOffset] = static_cast<std::byte>(a);
        } else {
            const core::f32 inv_a = 255.0f / static_cast<core::f32>(a);
            const auto unpremul = [inv_a](core::u8 c) noexcept -> std::byte {
                return static_cast<std::byte>(static_cast<core::u8>(
                    std::clamp(std::lround(static_cast<core::f32>(c) * inv_a), 0L, kMaxChannelLong)));
            };
            img.rgba[i] = unpremul(tex.rgba[i]);
            img.rgba[i + 1u] = unpremul(tex.rgba[i + 1u]);
            img.rgba[i + 2u] = unpremul(tex.rgba[i + 2u]);
            img.rgba[i + kRgbaAlphaOffset] = static_cast<std::byte>(a);
        }
    }
    out_frame.images.push_back(std::move(img));
}

void EmitTriangleToFrame(const ClipTriangle& src, const TriangleEmitContext& ctx, sim::RenderFrameOutput& out_frame) {
    sim::RenderTriangle tri{};
    tri.a = core::Vec2{src.a.x * ctx.inv_w, src.a.y * ctx.inv_h};
    tri.b = core::Vec2{src.b.x * ctx.inv_w, src.b.y * ctx.inv_h};
    tri.c = core::Vec2{src.c.x * ctx.inv_w, src.c.y * ctx.inv_h};
    tri.rgba = src.a.rgba;
    tri.rgba_b = src.b.rgba;
    tri.rgba_c = src.c.rgba;
    tri.has_vertex_colors = true;
    tri.layer = ctx.layer;
    tri.texture = ctx.tex_slot;
    if (ctx.tex_slot != 0u) {
        tri.uv_a = core::Vec2{src.a.u * ctx.tex_w, src.a.v * ctx.tex_h};
        tri.uv_b = core::Vec2{src.b.u * ctx.tex_w, src.b.v * ctx.tex_h};
        tri.uv_c = core::Vec2{src.c.u * ctx.tex_w, src.c.v * ctx.tex_h};
    }
    out_frame.triangles.push_back(tri);
}

#if defined(ENGINE_HAS_RMLUI)

struct StoredGeometry {
    std::vector<OverlayVertex> vertices{};
    std::vector<core::u32> indices{};
};

struct StoredTexture {
    core::i32 width = 0;
    core::i32 height = 0;
    core::u64 revision = 1u;
    std::vector<core::u8> rgba{};
};

struct GlyphKey {
    core::i32 size_px = kDefaultFontSizePx;
    core::u32 font_index = 0u;
    core::u32 glyph_id = 0u;
    bool fallback = false;

    [[nodiscard]] constexpr bool operator==(const GlyphKey&) const noexcept = default;
};

constexpr core::u64 kGlyphHashMul = 0x9e3779b97f4a7c15ULL;
constexpr core::u64 kGlyphFallbackMix = 0x517cc1b727220a95ULL;
constexpr core::u32 kGlyphFontIndexShift = 32u;
constexpr core::u8 kFallbackBorderMask = 0x11u;
constexpr core::u8 kFallbackCapRowMask = 0x0Eu;
constexpr core::u8 kFallbackInnerBitsMask = 0x07u;
constexpr core::u8 kFallbackSeedShiftA = 2u;
constexpr core::u8 kFallbackSeedShiftB = 4u;

struct GlyphKeyHash {
    [[nodiscard]] core::usize operator()(const GlyphKey& k) const noexcept {
        const core::u64 h1 = static_cast<core::u64>(static_cast<core::u32>(k.size_px)) * kGlyphHashMul;
        const core::u64 h2 =
            (static_cast<core::u64>(k.font_index) << kGlyphFontIndexShift) | static_cast<core::u64>(k.glyph_id);
        return static_cast<core::usize>(h1 ^ h2 ^ (k.fallback ? kGlyphFallbackMix : 0u));
    }
};

struct PackedGlyph {
    core::i32 x = 0;
    core::i32 y = 0;
    core::u32 width = 0u;
    core::u32 height = 0u;
    core::i32 bearing_x = 0;
    core::i32 bearing_y = 0;
};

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
    GlyphBitmap out{};
    out.left = 0;
    out.top = static_cast<core::i32>(h);
    out.width = w;
    out.height = h;
    out.coverage.assign(static_cast<core::usize>(w) * h, 0u);
    const auto rows = FallbackGlyphRows(ch);
    for (core::u32 gy = 0u; gy < kFallbackBitmapH; ++gy) {
        for (core::u32 gx = 0u; gx < kFallbackBitmapW; ++gx) {
            const bool lit = (rows[gy] & (1u << (kFallbackBitmapW - 1u - gx))) != 0u;
            if (!lit) continue;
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

class RmlGlyphAtlas {
public:
    RmlGlyphAtlas() { Reset(); }

    void Reset() {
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

    void ReleaseAllTextures() noexcept { m_render_textures.clear(); }

    void PurgeRetiredTextures(Rml::RenderManager& render_manager) noexcept {
        const auto it = m_render_textures.find(&render_manager);
        if (it != m_render_textures.end()) {
            it->second.retired.clear();
        }
    }

    [[nodiscard]] int Version() const noexcept { return m_version; }
    [[nodiscard]] core::i32 Width() const noexcept { return m_width; }
    [[nodiscard]] core::i32 Height() const noexcept { return m_height; }

    [[nodiscard]] const PackedGlyph* Find(const GlyphKey& key) const noexcept {
        const auto it = m_glyphs.find(key);
        return it == m_glyphs.end() ? nullptr : &it->second;
    }

    [[nodiscard]] const PackedGlyph* Insert(const GlyphKey& key, const GlyphBitmap& bitmap) {
        const auto gw = static_cast<core::i32>(bitmap.width);
        const auto gh = static_cast<core::i32>(bitmap.height);
        if (gw <= 0 || gh <= 0 ||
            bitmap.coverage.size() < static_cast<core::usize>(gw) * static_cast<core::usize>(gh)) {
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

    [[nodiscard]] Rml::Texture ResolveTexture(Rml::RenderManager& render_manager) {
        auto& slot = m_render_textures[&render_manager];
        if (!slot.current || (slot.materialized && slot.version != m_version)) {
            if (slot.current) {
                slot.retired.push_back(std::move(slot.current));
            }
            RmlGlyphAtlas* self = this;
            Rml::RenderManager* rm_ptr = &render_manager;
            slot.materialized = false;
            slot.version = m_version;
            slot.current =
                render_manager.MakeCallbackTexture([self, rm_ptr](const Rml::CallbackTextureInterface& iface) -> bool {
                    const auto it = self->m_render_textures.find(rm_ptr);
                    if (it != self->m_render_textures.end()) {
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

private:
    struct RenderManagerSlot {
        Rml::CallbackTexture current{};
        std::vector<Rml::CallbackTexture> retired{};
        int version = 0;
        bool materialized = false;
    };

    bool GrowAtlas() {
        const core::i32 next_w = std::min(m_width * 2, kMaxAtlasSize);
        const core::i32 next_h = std::min(m_height * 2, kMaxAtlasSize);
        if (next_w == m_width && next_h == m_height) return false;

        std::vector<core::u8> next_rgba(
            static_cast<core::usize>(next_w) * static_cast<core::usize>(next_h) * kRgbaStride, 0u);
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

    bool ReserveShelfSlot(core::i32 gw, core::i32 gh) {
        while (true) {
            if (m_cursor_x + gw + kAtlasGlyphPad > m_width) {
                m_cursor_x = kAtlasGlyphPad;
                m_cursor_y += m_shelf_height + kAtlasGlyphPad;
                m_shelf_height = 0;
            }
            if (m_cursor_y + gh + kAtlasGlyphPad <= m_height && m_cursor_x + gw + kAtlasGlyphPad <= m_width) {
                return true;
            }
            if (!GrowAtlas()) return false;
        }
    }

    void BlitPremultipliedCoverage(core::i32 dst_x, core::i32 dst_y, core::i32 gw, core::i32 gh,
                                   const std::vector<core::u8>& coverage) noexcept {
        for (core::i32 row = 0; row < gh; ++row) {
            for (core::i32 col = 0; col < gw; ++col) {
                const core::u8 cov = coverage[(static_cast<core::usize>(row) * static_cast<core::usize>(gw)) +
                                              static_cast<core::usize>(col)];
                const core::usize off = ((static_cast<core::usize>(dst_y + row) * static_cast<core::usize>(m_width)) +
                                         static_cast<core::usize>(dst_x + col)) *
                                        kRgbaStride;
                m_rgba[off] = cov;
                m_rgba[off + 1u] = cov;
                m_rgba[off + 2u] = cov;
                m_rgba[off + kRgbaAlphaOffset] = cov;
            }
        }
    }

    core::i32 m_width = kInitialAtlasSize;
    core::i32 m_height = kInitialAtlasSize;
    core::i32 m_cursor_x = kAtlasGlyphPad;
    core::i32 m_cursor_y = kAtlasGlyphPad;
    core::i32 m_shelf_height = 0;
    int m_version = 1;
    std::vector<core::u8> m_rgba{};
    ankerl::unordered_dense::map<GlyphKey, PackedGlyph, GlyphKeyHash> m_glyphs{};
    ankerl::unordered_dense::map<Rml::RenderManager*, RenderManagerSlot> m_render_textures{};
};

class RmlSystemBackend final : public Rml::SystemInterface {
public:
    void SetElapsed(core::f64 elapsed) noexcept { m_elapsed = elapsed; }
    void Reset() noexcept { m_elapsed = 0.0; }

    double GetElapsedTime() override { return m_elapsed; }

    bool LogMessage(Rml::Log::Type type, const Rml::String& message) override {
        if (type == Rml::Log::LT_ERROR || type == Rml::Log::LT_ASSERT) {
            core::LogMessage(core::LogLevel::Error, "rmlui", message);
        } else if (type == Rml::Log::LT_WARNING) {
            core::LogMessage(core::LogLevel::Warn, "rmlui", message);
        }
        return true;
    }

private:
    core::f64 m_elapsed = 0.0;
};

class RmlRenderBackend final : public Rml::RenderInterface {
public:
    void BeginFrame(OverlayFrameOutput& out_frame) noexcept {
        m_frame = &out_frame;
        m_frame->ClearFrame();
        m_scissor = OverlayScissorRect{};
    }

    void EndFrame(core::i32 viewport_w, core::i32 viewport_h, core::u64 content_generation) {
        if (m_frame != nullptr) {
            m_frame->compiled_geometry_count = static_cast<core::u64>(m_geometries.size());
            m_frame->active_texture_count = static_cast<core::u64>(m_textures.size());
            m_frame->cached_viewport_width = viewport_w;
            m_frame->cached_viewport_height = viewport_h;
            m_frame->cached_content_generation = content_generation;
            CollectReferencedTextures(*m_frame);
            m_frame->valid = true;
        }
        m_frame = nullptr;
    }

    void Reset() {
        m_frame = nullptr;
        m_scissor = OverlayScissorRect{};
        m_next_geometry_id = 1u;
        m_next_texture_id = 1u;
        m_geometries.clear();
        m_textures.clear();
    }

    Rml::CompiledGeometryHandle CompileGeometry(Rml::Span<const Rml::Vertex> vertices,
                                                Rml::Span<const int> indices) override {
        StoredGeometry geom{};
        geom.vertices.reserve(vertices.size());
        for (const Rml::Vertex& v : vertices) {
            geom.vertices.push_back(OverlayVertex{
                .x = v.position.x,
                .y = v.position.y,
                .u = v.tex_coord.x,
                .v = v.tex_coord.y,
                .r = v.colour.red,
                .g = v.colour.green,
                .b = v.colour.blue,
                .a = v.colour.alpha,
            });
        }
        geom.indices.reserve(indices.size());
        for (const int idx : indices) {
            geom.indices.push_back(idx >= 0 ? static_cast<core::u32>(idx) : 0u);
        }
        const core::u64 id = m_next_geometry_id++;
        m_geometries.emplace(id, std::move(geom));
        return static_cast<Rml::CompiledGeometryHandle>(id);
    }

    void RenderGeometry(Rml::CompiledGeometryHandle geometry, Rml::Vector2f translation,
                        Rml::TextureHandle texture) override {
        if (m_frame == nullptr) return;
        const auto it = m_geometries.find(static_cast<core::u64>(geometry));
        if (it == m_geometries.end()) return;

        const StoredGeometry& geom = it->second;
        OverlayDrawCommand cmd{};
        cmd.geometry_id = static_cast<core::u64>(geometry);
        cmd.texture_id = static_cast<core::u64>(texture);
        cmd.translate_x = translation.x;
        cmd.translate_y = translation.y;
        cmd.scissor = m_scissor;
        cmd.blend_state = rhi::BlendState::PremultipliedAlpha;
        cmd.vertex_offset = m_frame->vertices.size();
        cmd.vertex_count = geom.vertices.size();
        cmd.index_offset = m_frame->indices.size();
        cmd.index_count = geom.indices.size();

        m_frame->vertices.insert(m_frame->vertices.end(), geom.vertices.begin(), geom.vertices.end());
        m_frame->indices.insert(m_frame->indices.end(), geom.indices.begin(), geom.indices.end());
        m_frame->commands.push_back(cmd);
    }

    void ReleaseGeometry(Rml::CompiledGeometryHandle geometry) override {
        m_geometries.erase(static_cast<core::u64>(geometry));
    }

    Rml::TextureHandle LoadTexture(Rml::Vector2i& texture_dimensions, const Rml::String&) override {
        texture_dimensions = Rml::Vector2i{1, 1};
        StoredTexture tex{
            .width = 1,
            .height = 1,
            .revision = 1u,
            .rgba = {kWhiteChannel, kWhiteChannel, kWhiteChannel, kWhiteChannel},
        };
        const core::u64 id = m_next_texture_id++;
        m_textures.emplace(id, std::move(tex));
        return static_cast<Rml::TextureHandle>(id);
    }

    Rml::TextureHandle GenerateTexture(Rml::Span<const Rml::byte> source, Rml::Vector2i source_dimensions) override {
        StoredTexture tex{};
        tex.width = std::max(0, source_dimensions.x);
        tex.height = std::max(0, source_dimensions.y);
        tex.revision = m_next_texture_revision++;
        tex.rgba.assign(source.begin(), source.end());
        const core::u64 id = m_next_texture_id++;
        m_textures.emplace(id, std::move(tex));
        return static_cast<Rml::TextureHandle>(id);
    }

    void ReleaseTexture(Rml::TextureHandle texture) override { m_textures.erase(static_cast<core::u64>(texture)); }

    void EnableScissorRegion(bool enable) override { m_scissor.enabled = enable; }

    void SetScissorRegion(Rml::Rectanglei region) override {
        m_scissor.x = region.Left();
        m_scissor.y = region.Top();
        m_scissor.width = region.Width();
        m_scissor.height = region.Height();
    }

private:
    void CollectReferencedTextures(OverlayFrameOutput& out_frame) const {
        ankerl::unordered_dense::set<core::u64> seen{};
        for (const OverlayDrawCommand& cmd : out_frame.commands) {
            if (cmd.texture_id == 0u || !seen.insert(cmd.texture_id).second) continue;
            const auto it = m_textures.find(cmd.texture_id);
            if (it == m_textures.end()) continue;
            out_frame.textures.push_back(OverlayTexture{
                .id = cmd.texture_id,
                .width = it->second.width,
                .height = it->second.height,
                .revision = it->second.revision,
                .rgba = it->second.rgba,
            });
        }
    }

    OverlayFrameOutput* m_frame = nullptr;
    OverlayScissorRect m_scissor{};
    core::u64 m_next_geometry_id = 1u;
    core::u64 m_next_texture_id = 1u;
    core::u64 m_next_texture_revision = 1u;
    ankerl::unordered_dense::map<core::u64, StoredGeometry> m_geometries{};
    ankerl::unordered_dense::map<core::u64, StoredTexture> m_textures{};
};

class RmlFontBackend final : public Rml::FontEngineInterface {
public:
    struct FontSource {
        core::Str path{};
        std::vector<core::byte> bytes{};
    };

    struct FaceRecord {
        core::i32 size_px = kDefaultFontSizePx;
        Rml::FontMetrics metrics{};
        std::unique_ptr<TextShaper> shaper{};
        bool loaded_font = false;
    };

    void SetFileLoader(OverlayFileLoader loader) noexcept { m_file_loader = loader; }

    bool LoadFontFace(const Rml::String& file_name, int, bool fallback_face, Rml::Style::FontWeight) override {
        if (file_name.empty()) return false;
        TextShaper probe{};
        FontSource source{.path = core::Str{file_name}, .bytes = {}};
        if (!probe.LoadFontFile(file_name, static_cast<core::u32>(kDefaultFontSizePx))) {
            core::Str raw{};
            if (m_file_loader.read == nullptr || !m_file_loader.read(m_file_loader.ctx, file_name, raw) ||
                raw.empty()) {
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

    Rml::FontFaceHandle GetFontFaceHandle(const Rml::String&, Rml::Style::FontStyle, Rml::Style::FontWeight,
                                          int size) override {
        const core::i32 clamped = std::clamp(size, kMinFontSizePx, kMaxFontSizePx);
        const auto existing = m_size_to_handle.find(clamped);
        if (existing != m_size_to_handle.end()) return existing->second;

        FaceRecord rec{};
        rec.size_px = clamped;
        rec.metrics.size = clamped;
        rec.metrics.ascent = static_cast<core::f32>(clamped) * kFontAscentRatio;
        rec.metrics.descent = static_cast<core::f32>(clamped) * kFontDescentRatio;
        rec.metrics.line_spacing = static_cast<core::f32>(clamped) * kFontLineSpacingRatio;
        rec.metrics.x_height = static_cast<core::f32>(clamped) * kFontXHeightRatio;
        rec.metrics.underline_position = static_cast<core::f32>(clamped) * kFontUnderlinePosRatio;
        rec.metrics.underline_thickness =
            std::max(1.0f, static_cast<core::f32>(clamped) * kFontUnderlineThicknessRatio);
        ConfigureFaceShaper(rec);

        const auto handle = static_cast<Rml::FontFaceHandle>(m_next_face_id++);
        m_faces.emplace(handle, std::move(rec));
        m_size_to_handle.emplace(clamped, handle);
        return handle;
    }

    const Rml::FontMetrics& GetFontMetrics(Rml::FontFaceHandle handle) override {
        const auto it = m_faces.find(handle);
        return it != m_faces.end() ? it->second.metrics : m_default_metrics;
    }

    int GetStringWidth(Rml::FontFaceHandle handle, Rml::StringView string, const Rml::TextShapingContext&,
                       Rml::Character) override {
        const auto it = m_faces.find(handle);
        const core::i32 size_px = it != m_faces.end() ? it->second.size_px : kDefaultFontSizePx;
        return MeasureUtf8(core::StrView{string.begin(), string.size()}, size_px);
    }

    int GenerateString(Rml::RenderManager& render_manager, Rml::FontFaceHandle face_handle, Rml::FontEffectsHandle,
                       Rml::StringView string, Rml::Vector2f position, Rml::ColourbPremultiplied colour, float,
                       const Rml::TextShapingContext&, Rml::TexturedMeshList& mesh_list) override {
        const core::StrView text{string.begin(), string.size()};
        if (text.empty()) return 0;

        auto it = m_faces.find(face_handle);
        const core::i32 size_px = it != m_faces.end() ? it->second.size_px : kDefaultFontSizePx;
        Rml::Mesh mesh{};
        const core::i32 advance_px = (it != m_faces.end() && it->second.loaded_font && it->second.shaper)
                                         ? EmitShapedGlyphQuads(it->second, text, position, colour, mesh)
                                         : EmitFallbackGlyphQuads(size_px, text, position, colour, mesh);
        if (mesh.vertices.empty()) return advance_px;

        Rml::TexturedMesh textured{};
        textured.mesh = std::move(mesh);
        textured.texture = m_atlas.ResolveTexture(render_manager);
        mesh_list.push_back(std::move(textured));
        return advance_px;
    }

    int GetVersion(Rml::FontFaceHandle) override { return m_atlas.Version(); }

    void ReleaseFontResources() override {
        m_atlas.ReleaseAllTextures();
        m_faces.clear();
        m_size_to_handle.clear();
    }

    void PurgeRetiredTextures(Rml::RenderManager& render_manager) noexcept {
        m_atlas.PurgeRetiredTextures(render_manager);
    }

    void Reset() {
        m_file_loader = {};
        m_primary_font = {};
        m_fallback_fonts.clear();
        m_next_face_id = 1u;
        m_faces.clear();
        m_size_to_handle.clear();
        m_atlas.Reset();
    }

    [[nodiscard]] core::i32 MeasureUtf8(core::StrView text, core::i32 size_px) {
        if (text.empty()) return 0;
        if (!m_primary_font.path.empty() && !m_size_to_handle.contains(size_px)) {
            (void)GetFontFaceHandle({}, Rml::Style::FontStyle::Normal, Rml::Style::FontWeight::Normal, size_px);
        }
        const auto it = m_size_to_handle.find(size_px);
        if (it != m_size_to_handle.end()) {
            const auto face_it = m_faces.find(it->second);
            if (face_it != m_faces.end() && face_it->second.loaded_font && face_it->second.shaper) {
                const ShapedRun shaped = face_it->second.shaper->ShapeUtf8(text);
                if (shaped.total_advance_x > 0.0f) {
                    return static_cast<core::i32>(std::lround(shaped.total_advance_x));
                }
            }
        }
        const core::f32 glyph_advance = static_cast<core::f32>(size_px) * kFallbackAdvanceRatio;
        return static_cast<core::i32>(std::lround(static_cast<core::f32>(text.size()) * glyph_advance));
    }

private:
    void ConfigureFaceShaper(FaceRecord& rec) {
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

    void AppendGlyphQuad(Rml::Mesh& mesh, const PackedGlyph& glyph, core::f32 x0, core::f32 y0,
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
        mesh.indices.push_back(base);
        mesh.indices.push_back(base + 1);
        mesh.indices.push_back(base + 2);
        mesh.indices.push_back(base);
        mesh.indices.push_back(base + 2);
        mesh.indices.push_back(base + kQuadBottomLeftIndex);
    }

    [[nodiscard]] core::i32 EmitShapedGlyphQuads(FaceRecord& face, core::StrView text, Rml::Vector2f position,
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

    [[nodiscard]] core::i32 EmitFallbackGlyphQuads(core::i32 size_px, core::StrView text, Rml::Vector2f position,
                                                   Rml::ColourbPremultiplied colour, Rml::Mesh& mesh) {
        const core::f32 advance = static_cast<core::f32>(size_px) * kFallbackAdvanceRatio;
        core::f32 pen_x = position.x;
        for (const core::c8 raw_ch : text) {
            const auto ch = static_cast<core::u8>(raw_ch);
            if (ch > kAsciiPrintableMin) {
                const GlyphKey key{size_px, 0u, static_cast<core::u32>(ch), true};
                const PackedGlyph* packed = m_atlas.Find(key);
                if (packed == nullptr) {
                    packed = m_atlas.Insert(key, RasterizeFallbackGlyph(ch, size_px));
                }
                if (packed != nullptr && packed->width > 0u && packed->height > 0u) {
                    const core::f32 gy = position.y - static_cast<core::f32>(packed->bearing_y);
                    AppendGlyphQuad(mesh, *packed, std::floor(pen_x), std::floor(gy), colour);
                }
            }
            pen_x += advance;
        }
        return static_cast<core::i32>(std::lround(pen_x - position.x));
    }

    OverlayFileLoader m_file_loader{};
    FontSource m_primary_font{};
    std::vector<FontSource> m_fallback_fonts{};
    core::u64 m_next_face_id = 1u;
    ankerl::unordered_dense::map<Rml::FontFaceHandle, FaceRecord> m_faces{};
    ankerl::unordered_dense::map<core::i32, Rml::FontFaceHandle> m_size_to_handle{};
    RmlGlyphAtlas m_atlas{};
    Rml::FontMetrics m_default_metrics{
        .size = kDefaultFontSizePx,
        .ascent = static_cast<core::f32>(kDefaultFontSizePx) * kFontAscentRatio,
        .descent = static_cast<core::f32>(kDefaultFontSizePx) * kFontDescentRatio,
        .line_spacing = static_cast<core::f32>(kDefaultFontSizePx) * kFontLineSpacingRatio,
        .x_height = static_cast<core::f32>(kDefaultFontSizePx) * kFontXHeightRatio,
        .underline_position = 2.0f,
        .underline_thickness = 1.0f,
        .has_ellipsis = false,
    };
};

class RmlFileBackend final : public Rml::FileInterface {
public:
    void SetLoader(OverlayFileLoader loader) noexcept { m_loader = loader; }

    void Reset() {
        m_loader = {};
        m_open_files.clear();
        m_next_handle = 1u;
    }

    Rml::FileHandle Open(const Rml::String& path) override {
        if (m_loader.read == nullptr) return 0;
        core::Str data{};
        const core::Str normalized = NormalizePath(path);
        if (!m_loader.read(m_loader.ctx, normalized, data)) return 0;
        const auto handle = static_cast<Rml::FileHandle>(m_next_handle++);
        m_open_files.emplace(handle, OpenFile{std::move(data), 0u});
        return handle;
    }

    void Close(Rml::FileHandle file) override { m_open_files.erase(file); }

    core::usize Read(void* buffer, core::usize size, Rml::FileHandle file) override {
        auto it = m_open_files.find(file);
        if (it == m_open_files.end() || buffer == nullptr || size == 0u) return 0u;
        OpenFile& f = it->second;
        if (f.cursor >= f.bytes.size()) return 0u;
        const core::usize avail = f.bytes.size() - f.cursor;
        const core::usize count = std::min(avail, size);
        std::memcpy(buffer, f.bytes.data() + f.cursor, count);
        f.cursor += count;
        return count;
    }

    bool Seek(Rml::FileHandle file, long offset, int origin) override {
        auto it = m_open_files.find(file);
        if (it == m_open_files.end()) return false;
        const auto len = static_cast<long>(it->second.bytes.size());
        long target = 0;
        if (origin == SEEK_SET) {
            target = offset;
        } else if (origin == SEEK_CUR) {
            target = static_cast<long>(it->second.cursor) + offset;
        } else if (origin == SEEK_END) {
            target = len + offset;
        } else {
            return false;
        }
        if (target < 0 || target > len) return false;
        it->second.cursor = static_cast<core::usize>(target);
        return true;
    }

    core::usize Tell(Rml::FileHandle file) override {
        const auto it = m_open_files.find(file);
        return it != m_open_files.end() ? it->second.cursor : 0u;
    }

    core::usize Length(Rml::FileHandle file) override {
        const auto it = m_open_files.find(file);
        return it != m_open_files.end() ? it->second.bytes.size() : 0u;
    }

private:
    struct OpenFile {
        core::Str bytes{};
        core::usize cursor = 0u;
    };

    [[nodiscard]] static core::Str NormalizePath(core::StrView raw) {
        std::vector<core::StrView> parts{};
        const bool leading_slash = !raw.empty() && raw.front() == '/';
        core::usize i = 0u;
        while (i < raw.size()) {
            while (i < raw.size() && (raw[i] == '/' || raw[i] == '\\')) ++i;
            const core::usize start = i;
            while (i < raw.size() && raw[i] != '/' && raw[i] != '\\') ++i;
            const core::StrView seg = raw.substr(start, i - start);
            if (seg.empty() || seg == ".") continue;
            if (seg == ".." && !parts.empty() && parts.back() != "..") {
                parts.pop_back();
            } else {
                parts.push_back(seg);
            }
        }
        core::Str out{};
        if (leading_slash) out.push_back('/');
        for (core::usize p = 0u; p < parts.size(); ++p) {
            if (p > 0u) out.push_back('/');
            out.append(parts[p]);
        }
        return out;
    }

    OverlayFileLoader m_loader{};
    core::u64 m_next_handle = 1u;
    ankerl::unordered_dense::map<Rml::FileHandle, OpenFile> m_open_files{};
};

// Coordinates process-wide Rml::Initialise / Rml::Shutdown across multiple OverlayHost instances
// so destroying one host never tears down global interfaces still used by another live host.
struct RmlGlobalRuntime {
    std::mutex mutex{};
    RmlSystemBackend system{};
    RmlRenderBackend render{};
    RmlFontBackend font{};
    RmlFileBackend files{};
    core::u64 active_hosts = 0u;
    core::u64 next_context_id = 1u;

    [[nodiscard]] bool AcquireLocked() {
        if (active_hosts == 0u) {
            Rml::SetSystemInterface(&system);
            Rml::SetRenderInterface(&render);
            Rml::SetFontEngineInterface(&font);
            Rml::SetFileInterface(&files);
            if (!Rml::Initialise()) {
                Rml::SetFileInterface(nullptr);
                Rml::SetFontEngineInterface(nullptr);
                Rml::SetRenderInterface(nullptr);
                Rml::SetSystemInterface(nullptr);
                return false;
            }
        }
        ++active_hosts;
        return true;
    }

    void ReleaseLocked() noexcept {
        if (active_hosts == 0u) return;
        --active_hosts;
        if (active_hosts == 0u) {
            font.ReleaseFontResources();
            Rml::Shutdown();
            Rml::SetFileInterface(nullptr);
            Rml::SetFontEngineInterface(nullptr);
            Rml::SetRenderInterface(nullptr);
            Rml::SetSystemInterface(nullptr);
            render.Reset();
            font.Reset();
            files.Reset();
            system.Reset();
        }
    }
};

[[nodiscard]] RmlGlobalRuntime& GlobalRmlRuntime() noexcept {
    static RmlGlobalRuntime runtime{};
    return runtime;
}

class ScopedHostBindings {
public:
    ScopedHostBindings(RmlGlobalRuntime& runtime, OverlayFileLoader loader, core::f64 elapsed) noexcept
        : m_runtime(runtime) {
        m_runtime.files.SetLoader(loader);
        m_runtime.font.SetFileLoader(loader);
        m_runtime.system.SetElapsed(elapsed);
    }

    ~ScopedHostBindings() noexcept {
        m_runtime.files.SetLoader(OverlayFileLoader{});
        m_runtime.font.SetFileLoader(OverlayFileLoader{});
    }

    ScopedHostBindings(const ScopedHostBindings&) = delete;
    ScopedHostBindings& operator=(const ScopedHostBindings&) = delete;

private:
    RmlGlobalRuntime& m_runtime;
};

#endif

} // namespace internal

#if defined(ENGINE_HAS_RMLUI)

struct OverlayHost::Impl {
    OverlayFileLoader file_loader{};
    Rml::String context_name{};
    Rml::Context* context = nullptr;
    core::f64 elapsed = 0.0;
    core::i32 viewport_width = 0;
    core::i32 viewport_height = 0;
    core::u64 content_generation = 0u;
    bool initialized = false;
};

OverlayHost::OverlayHost() : m_impl(std::make_unique<Impl>()) {}

OverlayHost::~OverlayHost() {
    Shutdown();
}

bool OverlayHost::IsAvailable() noexcept {
    return true;
}

core::u64 OverlayHost::ActiveHostCount() noexcept {
    auto& runtime = internal::GlobalRmlRuntime();
    std::scoped_lock lock{runtime.mutex};
    return runtime.active_hosts;
}

void OverlayHost::SetFileLoader(OverlayFileLoader loader) noexcept {
    if (m_impl) m_impl->file_loader = loader;
}

bool OverlayHost::Initialize(core::i32 viewport_width, core::i32 viewport_height, core::StrView context_name) {
    if (m_impl->initialized) Shutdown();
    auto& runtime = internal::GlobalRmlRuntime();
    std::scoped_lock lock{runtime.mutex};
    if (!runtime.AcquireLocked()) return false;

    const core::i32 w = std::max(1, viewport_width);
    const core::i32 h = std::max(1, viewport_height);
    Rml::String name = context_name.empty() ? Rml::String{"main"} : Rml::String{context_name};
    if (Rml::GetContext(name) != nullptr) {
        name += "#" + std::to_string(runtime.next_context_id++);
    }
    internal::ScopedHostBindings bindings{runtime, m_impl->file_loader, m_impl->elapsed};
    m_impl->context = Rml::CreateContext(name, Rml::Vector2i{w, h});
    if (m_impl->context == nullptr) {
        runtime.ReleaseLocked();
        return false;
    }
    m_impl->context_name = std::move(name);
    m_impl->viewport_width = w;
    m_impl->viewport_height = h;
    m_impl->initialized = true;
    ++m_impl->content_generation;
    return true;
}

void OverlayHost::Shutdown() noexcept {
    if (!m_impl || !m_impl->initialized) return;
    auto& runtime = internal::GlobalRmlRuntime();
    std::scoped_lock lock{runtime.mutex};
    if (m_impl->context != nullptr) {
        internal::ScopedHostBindings bindings{runtime, m_impl->file_loader, m_impl->elapsed};
        m_impl->context->UnloadAllDocuments();
        Rml::RemoveContext(m_impl->context_name);
        m_impl->context = nullptr;
    }
    m_impl->context_name.clear();
    m_impl->initialized = false;
    ++m_impl->content_generation;
    runtime.ReleaseLocked();
}

bool OverlayHost::IsInitialized() const noexcept {
    return m_impl != nullptr && m_impl->initialized;
}

void OverlayHost::Resize(core::i32 viewport_width, core::i32 viewport_height) {
    if (!IsInitialized() || m_impl->context == nullptr) return;
    const core::i32 w = std::max(1, viewport_width);
    const core::i32 h = std::max(1, viewport_height);
    if (m_impl->viewport_width == w && m_impl->viewport_height == h) return;
    auto& runtime = internal::GlobalRmlRuntime();
    std::scoped_lock lock{runtime.mutex};
    m_impl->context->SetDimensions(Rml::Vector2i{w, h});
    m_impl->viewport_width = w;
    m_impl->viewport_height = h;
    ++m_impl->content_generation;
}

void OverlayHost::AdvanceClock(core::f64 dt_seconds) noexcept {
    if (m_impl != nullptr && dt_seconds > 0.0) m_impl->elapsed += dt_seconds;
}

void OverlayHost::MarkContentDirty() noexcept {
    if (m_impl != nullptr) ++m_impl->content_generation;
}

core::u64 OverlayHost::ContentGeneration() const noexcept {
    return m_impl != nullptr ? m_impl->content_generation : 0u;
}

bool OverlayHost::LoadFontFace(core::StrView font_path, bool fallback_face) {
    if (!IsInitialized()) return false;
    auto& runtime = internal::GlobalRmlRuntime();
    std::scoped_lock lock{runtime.mutex};
    internal::ScopedHostBindings bindings{runtime, m_impl->file_loader, m_impl->elapsed};
    const bool ok = Rml::LoadFontFace(Rml::String{font_path}, fallback_face);
    if (ok) ++m_impl->content_generation;
    return ok;
}

bool OverlayHost::LoadDefaultSystemFonts(core::StrView primary_override) {
    if (!IsInitialized()) return false;
    const platform::SystemFontPaths font_paths = platform::DefaultSystemFontPaths();
    core::Str loaded_primary{};
    if (!primary_override.empty() && LoadFontFace(primary_override, false)) {
        loaded_primary = core::Str{primary_override};
    } else {
        for (const core::Str& candidate : font_paths.primary) {
            if (LoadFontFace(candidate, false)) {
                loaded_primary = candidate;
                break;
            }
        }
    }
    if (loaded_primary.empty()) return false;
    std::error_code ec;
    for (const core::Str& fb : font_paths.fallbacks) {
        if (fb == loaded_primary) continue;
        if (!std::filesystem::exists(fb, ec) || ec) continue;
        (void)LoadFontFace(fb, true);
    }
    return true;
}

bool OverlayHost::LoadDocument(core::StrView document_path) {
    if (!IsInitialized() || m_impl->context == nullptr || document_path.empty()) return false;
    auto& runtime = internal::GlobalRmlRuntime();
    std::scoped_lock lock{runtime.mutex};
    internal::ScopedHostBindings bindings{runtime, m_impl->file_loader, m_impl->elapsed};
    Rml::ElementDocument* doc = m_impl->context->LoadDocument(Rml::String{document_path});
    if (doc == nullptr) return false;
    doc->Show();
    ++m_impl->content_generation;
    return true;
}

bool OverlayHost::LoadDocumentFromMemory(core::StrView document_markup) {
    if (!IsInitialized() || m_impl->context == nullptr) return false;
    auto& runtime = internal::GlobalRmlRuntime();
    std::scoped_lock lock{runtime.mutex};
    internal::ScopedHostBindings bindings{runtime, m_impl->file_loader, m_impl->elapsed};
    Rml::ElementDocument* doc = m_impl->context->LoadDocumentFromMemory(Rml::String{document_markup});
    if (doc == nullptr) return false;
    doc->Show();
    ++m_impl->content_generation;
    return true;
}

bool OverlayHost::LoadDefaultDocument() {
    if (!IsInitialized()) return false;
    if (LoadDocument("ui/screens/field_hud.rml")) return true;
    if (LoadDocument("ui/screens/settings_and_mods.rml")) return true;
    constexpr core::StrView kDefaultFallbackHudMarkup =
        "<rml><head><style>body { width: 100%; height: 100%; } "
        ".hud { position: fixed; top: 8px; left: 8px; width: 220px; height: 28px; "
        "background-color: rgba(16,24,40,180); border-width: 1px; border-color: #6080b0; color: #ffffff; "
        "}</style></head>"
        "<body><div class=\"hud\">HUD Ready</div></body></rml>";
    return LoadDocumentFromMemory(kDefaultFallbackHudMarkup);
}

void OverlayHost::UnloadAllDocuments() {
    if (!IsInitialized() || m_impl->context == nullptr) return;
    auto& runtime = internal::GlobalRmlRuntime();
    std::scoped_lock lock{runtime.mutex};
    internal::ScopedHostBindings bindings{runtime, m_impl->file_loader, m_impl->elapsed};
    m_impl->context->UnloadAllDocuments();
    ++m_impl->content_generation;
}

core::i32 OverlayHost::MeasureTextWidth(core::StrView text, core::i32 font_size_px) const {
    if (!m_impl) return 0;
    auto& runtime = internal::GlobalRmlRuntime();
    std::scoped_lock lock{runtime.mutex};
    return runtime.font.MeasureUtf8(text, std::clamp(font_size_px, internal::kMinFontSizePx, internal::kMaxFontSizePx));
}

void OverlayHost::UpdateAndRender(OverlayFrameOutput& out_frame) {
    out_frame.ClearFrame();
    if (!IsInitialized() || m_impl->context == nullptr) return;
    auto& runtime = internal::GlobalRmlRuntime();
    std::scoped_lock lock{runtime.mutex};
    internal::ScopedHostBindings bindings{runtime, m_impl->file_loader, m_impl->elapsed};
    m_impl->context->Update();
    runtime.render.BeginFrame(out_frame);
    m_impl->context->Render();
    runtime.render.EndFrame(m_impl->viewport_width, m_impl->viewport_height, m_impl->content_generation);
    runtime.font.PurgeRetiredTextures(m_impl->context->GetRenderManager());
}

#else

struct OverlayHost::Impl {};

OverlayHost::OverlayHost() : m_impl(std::make_unique<Impl>()) {}
OverlayHost::~OverlayHost() = default;
bool OverlayHost::IsAvailable() noexcept {
    return false;
}
core::u64 OverlayHost::ActiveHostCount() noexcept {
    return 0u;
}
void OverlayHost::SetFileLoader(OverlayFileLoader) noexcept {}
bool OverlayHost::Initialize(core::i32, core::i32, core::StrView) {
    return false;
}
void OverlayHost::Shutdown() noexcept {}
bool OverlayHost::IsInitialized() const noexcept {
    return false;
}
void OverlayHost::Resize(core::i32, core::i32) {}
void OverlayHost::AdvanceClock(core::f64) noexcept {}
void OverlayHost::MarkContentDirty() noexcept {}
core::u64 OverlayHost::ContentGeneration() const noexcept {
    return 0u;
}
bool OverlayHost::LoadFontFace(core::StrView, bool) {
    return false;
}
bool OverlayHost::LoadDefaultSystemFonts(core::StrView) {
    return false;
}
bool OverlayHost::LoadDocument(core::StrView) {
    return false;
}
bool OverlayHost::LoadDocumentFromMemory(core::StrView) {
    return false;
}
bool OverlayHost::LoadDefaultDocument() {
    return false;
}
void OverlayHost::UnloadAllDocuments() {}
core::i32 OverlayHost::MeasureTextWidth(core::StrView, core::i32) const {
    return 0;
}
void OverlayHost::UpdateAndRender(OverlayFrameOutput& out_frame) {
    out_frame.ClearFrame();
}

#endif

namespace internal {

struct ClampedScissor {
    core::f32 x0 = 0.0f;
    core::f32 y0 = 0.0f;
    core::f32 x1 = 0.0f;
    core::f32 y1 = 0.0f;
    bool enabled = false;
    bool empty = false;
};

[[nodiscard]] ClampedScissor ClampScissorRect(const OverlayScissorRect& scissor, core::i32 viewport_width,
                                              core::i32 viewport_height) noexcept {
    if (!scissor.enabled) {
        return ClampedScissor{
            0.0f, 0.0f, static_cast<core::f32>(viewport_width), static_cast<core::f32>(viewport_height), false, false};
    }
    const core::f32 x0 = static_cast<core::f32>(std::clamp(scissor.x, 0, viewport_width));
    const core::f32 y0 = static_cast<core::f32>(std::clamp(scissor.y, 0, viewport_height));
    const core::f32 x1 = static_cast<core::f32>(std::clamp(scissor.x + scissor.width, 0, viewport_width));
    const core::f32 y1 = static_cast<core::f32>(std::clamp(scissor.y + scissor.height, 0, viewport_height));
    return ClampedScissor{x0, y0, x1, y1, true, x1 <= x0 || y1 <= y0};
}

void EmitOverlayCommandQuads(const OverlayFrameOutput& rml_frame, const OverlayDrawCommand& cmd,
                             const ankerl::unordered_dense::map<core::u64, core::u32>& tex_slots,
                             core::i32 viewport_width, core::i32 viewport_height, core::u32 layer,
                             sim::RenderFrameOutput& out_frame) {
    if (cmd.index_count < kVerticesPerTriangle || cmd.vertex_count == 0u) return;
    if (cmd.vertex_offset + cmd.vertex_count > rml_frame.vertices.size()) return;
    if (cmd.index_offset + cmd.index_count > rml_frame.indices.size()) return;

    const ClampedScissor scissor = ClampScissorRect(cmd.scissor, viewport_width, viewport_height);
    if (scissor.empty) return;

    core::u32 tex_slot = 0u;
    core::f32 tex_w = 1.0f;
    core::f32 tex_h = 1.0f;
    if (cmd.texture_id != 0u) {
        if (const auto it = tex_slots.find(cmd.texture_id); it != tex_slots.end()) {
            tex_slot = it->second;
            const auto& img = out_frame.images[tex_slot - 1u];
            tex_w = static_cast<core::f32>(img.width);
            tex_h = static_cast<core::f32>(img.height);
        }
    }

    const TriangleEmitContext emit_ctx{
        .inv_w = 1.0f / static_cast<core::f32>(viewport_width),
        .inv_h = 1.0f / static_cast<core::f32>(viewport_height),
        .tex_slot = tex_slot,
        .tex_w = tex_w,
        .tex_h = tex_h,
        .layer = layer,
    };
    const ScissorRectF scissor_rect{scissor.x0, scissor.y0, scissor.x1, scissor.y1};
    const auto make_clip = [&cmd](const OverlayVertex& v) noexcept {
        return ClipVertex{
            .x = v.x + cmd.translate_x,
            .y = v.y + cmd.translate_y,
            .u = v.u,
            .v = v.v,
            .rgba = UnpremultiplyVertexColor(v),
        };
    };

    for (core::usize i = 0u; i + 2u < cmd.index_count; i += kVerticesPerTriangle) {
        const core::u32 ia = rml_frame.indices[cmd.index_offset + i];
        const core::u32 ib = rml_frame.indices[cmd.index_offset + i + 1u];
        const core::u32 ic = rml_frame.indices[cmd.index_offset + i + 2u];
        if (ia >= cmd.vertex_count || ib >= cmd.vertex_count || ic >= cmd.vertex_count) continue;

        const ClipTriangle src{
            .a = make_clip(rml_frame.vertices[cmd.vertex_offset + ia]),
            .b = make_clip(rml_frame.vertices[cmd.vertex_offset + ib]),
            .c = make_clip(rml_frame.vertices[cmd.vertex_offset + ic]),
        };
        if (!scissor.enabled) {
            EmitTriangleToFrame(src, emit_ctx, out_frame);
            continue;
        }
        std::array<ClipVertex, kMaxClippedVerts> clipped{};
        const core::usize clipped_n = ClipTriangleToScissor(src, scissor_rect, clipped);
        for (core::usize k = 1u; k + 1u < clipped_n; ++k) {
            EmitTriangleToFrame(ClipTriangle{clipped[0], clipped[k], clipped[k + 1u]}, emit_ctx, out_frame);
        }
    }
}

} // namespace internal

std::unique_ptr<IOverlayHost> CreateOverlayHost() {
    return std::make_unique<OverlayHost>();
}

void EmitOverlayFrameQuads(const OverlayFrameOutput& overlay_frame, core::i32 viewport_width, core::i32 viewport_height,
                           core::u32 layer, sim::RenderFrameOutput& out_frame) {
    if (viewport_width <= 0 || viewport_height <= 0) return;

    ankerl::unordered_dense::map<core::u64, core::u32> tex_slots{};
    for (const OverlayTexture& tex : overlay_frame.textures) {
        if (tex.id == 0u || tex.width <= 0 || tex.height <= 0 || tex.rgba.empty()) continue;
        internal::AppendUnpremultipliedImage(tex, layer, out_frame);
        tex_slots.emplace(tex.id, static_cast<core::u32>(out_frame.images.size()));
    }

    for (const OverlayDrawCommand& cmd : overlay_frame.commands) {
        internal::EmitOverlayCommandQuads(overlay_frame, cmd, tex_slots, viewport_width, viewport_height, layer,
                                          out_frame);
    }
}

bool EmitOverlayFrame(IOverlayHost& host, OverlayFrameOutput& cache, core::i32 viewport_width,
                      core::i32 viewport_height, bool has_focus, core::u32 layer, sim::RenderFrameOutput& out_frame) {
    if (!host.IsInitialized() || viewport_width <= 0 || viewport_height <= 0) return false;
    const core::u64 generation = host.ContentGeneration();
    if (cache.IsCacheValidFor(viewport_width, viewport_height, has_focus, generation)) {
        EmitOverlayFrameQuads(cache, viewport_width, viewport_height, layer, out_frame);
        return true;
    }
    if (cache.cached_viewport_width != viewport_width || cache.cached_viewport_height != viewport_height) {
        host.Resize(viewport_width, viewport_height);
    }
    cache.InvalidateCache();
    host.UpdateAndRender(cache);
    cache.cached_has_focus = has_focus;
    EmitOverlayFrameQuads(cache, viewport_width, viewport_height, layer, out_frame);
    return false;
}

} // namespace client
