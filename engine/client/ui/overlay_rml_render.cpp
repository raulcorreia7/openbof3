#include <engine/core/format_adapters.hpp>
#include <engine/core/log/log.hpp>

#include "overlay_rml_internal.hpp"

#include <RmlUi/Core/Core.h>
#include <RmlUi/Core/FileInterface.h>
#include <algorithm>
#include <cmath>
#include <utility>

#if defined(ENGINE_HAS_RMLUI)

namespace client::internal {

double RmlSystemBackend::GetElapsedTime() {
    return m_elapsed;
}

bool RmlSystemBackend::LogMessage(Rml::Log::Type type, const Rml::String& message) {
    if (type == Rml::Log::LT_ERROR || type == Rml::Log::LT_ASSERT) {
        core::LogMessage(core::LogLevel::Error, "rmlui", message);
    } else if (type == Rml::Log::LT_WARNING) {
        core::LogMessage(core::LogLevel::Warn, "rmlui", message);
    }
    return true;
}

void RmlRenderBackend::BeginFrame(OverlayFrameOutput& out_frame) noexcept {
    m_frame = &out_frame;
    m_frame->ClearFrame();
    m_scissor = OverlayScissorRect{};
}

void RmlRenderBackend::EndFrame(core::i32 viewport_w, core::i32 viewport_h, core::u64 content_generation) {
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

void RmlRenderBackend::Reset() {
    m_frame = nullptr;
    m_scissor = OverlayScissorRect{};
    m_next_geometry_id = 1u;
    m_next_texture_id = 1u;
    m_geometries.clear();
    m_textures.clear();
}

namespace {

constexpr core::f32 kRepeatTileEpsilon = 1e-3f;
constexpr core::usize kMaxRepeatTilesPerAxis = 512u;
constexpr core::usize kMaxRepeatTilesTotal = 65536u;
constexpr core::usize kQuadVertCount = 4u;
constexpr core::usize kQuadIdxCount = 6u;

[[nodiscard]] bool TryBuildTiledRepeatQuad(Rml::Span<const Rml::Vertex> vertices, Rml::Span<const int> indices,
                                           StoredGeometry& out) {
    if (vertices.size() != kQuadVertCount || indices.size() != kQuadIdxCount) return false;
    core::f32 min_x = vertices[0].position.x;
    core::f32 max_x = min_x;
    core::f32 min_y = vertices[0].position.y;
    core::f32 max_y = min_y;
    core::f32 min_u = vertices[0].tex_coord.x;
    core::f32 max_u = min_u;
    core::f32 min_v = vertices[0].tex_coord.y;
    core::f32 max_v = min_v;
    const Rml::ColourbPremultiplied c0 = vertices[0].colour;
    for (core::usize i = 1u; i < kQuadVertCount; ++i) {
        if (vertices[i].colour != c0) return false;
        min_x = std::min(min_x, vertices[i].position.x);
        max_x = std::max(max_x, vertices[i].position.x);
        min_y = std::min(min_y, vertices[i].position.y);
        max_y = std::max(max_y, vertices[i].position.y);
        min_u = std::min(min_u, vertices[i].tex_coord.x);
        max_u = std::max(max_u, vertices[i].tex_coord.x);
        min_v = std::min(min_v, vertices[i].tex_coord.y);
        max_v = std::max(max_v, vertices[i].tex_coord.y);
    }
    if (!std::isfinite(min_x) || !std::isfinite(max_x) || !std::isfinite(min_y) || !std::isfinite(max_y) ||
        !std::isfinite(min_u) || !std::isfinite(max_u) || !std::isfinite(min_v) || !std::isfinite(max_v)) {
        return false;
    }
    const core::f32 span_u = max_u - min_u;
    const core::f32 span_v = max_v - min_v;
    const core::f32 span_x = max_x - min_x;
    const core::f32 span_y = max_y - min_y;
    constexpr core::f32 kMaxRepeatSpan = static_cast<core::f32>(kMaxRepeatTilesPerAxis);
    constexpr core::f32 kMaxAbsUvCoord = 1e6f;
    if (!std::isfinite(span_x) || !std::isfinite(span_y) || !std::isfinite(span_u) || !std::isfinite(span_v) ||
        span_x <= kRepeatTileEpsilon || span_y <= kRepeatTileEpsilon || span_u <= kRepeatTileEpsilon ||
        span_v <= kRepeatTileEpsilon || span_u > kMaxRepeatSpan || span_v > kMaxRepeatSpan ||
        std::abs(min_u) > kMaxAbsUvCoord || std::abs(max_u) > kMaxAbsUvCoord || std::abs(min_v) > kMaxAbsUvCoord ||
        std::abs(max_v) > kMaxAbsUvCoord) {
        return false;
    }
    if (min_u >= -kRepeatTileEpsilon && max_u <= 1.0f + kRepeatTileEpsilon && min_v >= -kRepeatTileEpsilon &&
        max_v <= 1.0f + kRepeatTileEpsilon) {
        return false;
    }
    // Verify quad is axis-aligned with monotonic UV mapping so tiling is exact.
    for (core::usize i = 0u; i < kQuadVertCount; ++i) {
        const core::f32 nx = (vertices[i].position.x - min_x) / span_x;
        const core::f32 ny = (vertices[i].position.y - min_y) / span_y;
        const core::f32 nu = (vertices[i].tex_coord.x - min_u) / span_u;
        const core::f32 nv = (vertices[i].tex_coord.y - min_v) / span_v;
        const bool x_edge = (nx <= kRepeatTileEpsilon || nx >= 1.0f - kRepeatTileEpsilon);
        const bool y_edge = (ny <= kRepeatTileEpsilon || ny >= 1.0f - kRepeatTileEpsilon);
        if (!x_edge || !y_edge || std::abs(nx - nu) > 0.02f || std::abs(ny - nv) > 0.02f) return false;
    }

    const auto u_start = static_cast<core::i32>(std::floor(min_u));
    const auto u_end = static_cast<core::i32>(std::ceil(max_u));
    const auto v_start = static_cast<core::i32>(std::floor(min_v));
    const auto v_end = static_cast<core::i32>(std::ceil(max_v));
    const core::usize tiles_x = static_cast<core::usize>(std::max(1, u_end - u_start));
    const core::usize tiles_y = static_cast<core::usize>(std::max(1, v_end - v_start));
    if (tiles_x > kMaxRepeatTilesPerAxis || tiles_y > kMaxRepeatTilesPerAxis ||
        tiles_x * tiles_y > kMaxRepeatTilesTotal) {
        return false;
    }

    out.vertices.reserve(tiles_x * tiles_y * kQuadVertCount);
    out.indices.reserve(tiles_x * tiles_y * kQuadIdxCount);
    for (core::i32 ty = v_start; ty < v_end; ++ty) {
        const core::f32 v0_world = std::max(min_v, static_cast<core::f32>(ty));
        const core::f32 v1_world = std::min(max_v, static_cast<core::f32>(ty + 1));
        if (v1_world - v0_world <= kRepeatTileEpsilon) continue;
        const core::f32 y0 = min_y + ((v0_world - min_v) / span_v) * span_y;
        const core::f32 y1 = min_y + ((v1_world - min_v) / span_v) * span_y;
        const core::f32 lv0 = std::clamp(v0_world - static_cast<core::f32>(ty), 0.0f, 1.0f);
        const core::f32 lv1 = std::clamp(v1_world - static_cast<core::f32>(ty), 0.0f, 1.0f);
        for (core::i32 tx = u_start; tx < u_end; ++tx) {
            const core::f32 u0_world = std::max(min_u, static_cast<core::f32>(tx));
            const core::f32 u1_world = std::min(max_u, static_cast<core::f32>(tx + 1));
            if (u1_world - u0_world <= kRepeatTileEpsilon) continue;
            const core::f32 x0 = min_x + ((u0_world - min_u) / span_u) * span_x;
            const core::f32 x1 = min_x + ((u1_world - min_u) / span_u) * span_x;
            const core::f32 lu0 = std::clamp(u0_world - static_cast<core::f32>(tx), 0.0f, 1.0f);
            const core::f32 lu1 = std::clamp(u1_world - static_cast<core::f32>(tx), 0.0f, 1.0f);
            const auto base = static_cast<core::u32>(out.vertices.size());
            out.vertices.push_back({x0, y0, lu0, lv0, c0.red, c0.green, c0.blue, c0.alpha});
            out.vertices.push_back({x1, y0, lu1, lv0, c0.red, c0.green, c0.blue, c0.alpha});
            out.vertices.push_back({x1, y1, lu1, lv1, c0.red, c0.green, c0.blue, c0.alpha});
            out.vertices.push_back({x0, y1, lu0, lv1, c0.red, c0.green, c0.blue, c0.alpha});
            out.indices.push_back(base + 0u);
            out.indices.push_back(base + 1u);
            out.indices.push_back(base + 2u);
            out.indices.push_back(base + 0u);
            out.indices.push_back(base + 2u);
            out.indices.push_back(base + 3u);
        }
    }
    return !out.indices.empty();
}

} // namespace

Rml::CompiledGeometryHandle RmlRenderBackend::CompileGeometry(Rml::Span<const Rml::Vertex> vertices,
                                                              Rml::Span<const int> indices) {
    StoredGeometry geom{};
    if (!TryBuildTiledRepeatQuad(vertices, indices, geom)) {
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
    }
    const core::u64 id = m_next_geometry_id++;
    m_geometries.emplace(id, std::move(geom));
    return static_cast<Rml::CompiledGeometryHandle>(id);
}

void RmlRenderBackend::RenderGeometry(Rml::CompiledGeometryHandle geometry, Rml::Vector2f translation,
                                      Rml::TextureHandle texture) {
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

void RmlRenderBackend::ReleaseGeometry(Rml::CompiledGeometryHandle geometry) {
    m_geometries.erase(static_cast<core::u64>(geometry));
}

namespace {

[[nodiscard]] core::Opt<StoredTexture> TryDecodePremulTexture(const Rml::String& source, core::u64 revision) {
    auto* file_iface = Rml::GetFileInterface();
    if (file_iface == nullptr || source.empty()) return std::nullopt;
    const Rml::FileHandle fh = file_iface->Open(source);
    if (fh == 0u) return std::nullopt;

    const core::usize len = file_iface->Length(fh);
    if (len == 0u) {
        file_iface->Close(fh);
        return std::nullopt;
    }
    std::vector<core::byte> raw(len);
    const core::usize read_n = file_iface->Read(raw.data(), len, fh);
    file_iface->Close(fh);
    if (read_n != len) return std::nullopt;

    constexpr core::usize kChannels = 4u;
    constexpr core::usize kAlphaChannel = 3u;
    constexpr core::u32 kRoundHalf = 127u;
    constexpr core::u32 kMaxByte = 255u;
    auto decoded = core::DecodeImage(core::ByteSpan{raw.data(), raw.size()});
    if (!decoded || decoded->width == 0u || decoded->height == 0u) return std::nullopt;
    const core::usize pixel_count =
        static_cast<core::usize>(decoded->width) * static_cast<core::usize>(decoded->height);
    if (decoded->rgba8.size() < pixel_count * kChannels) return std::nullopt;

    StoredTexture tex{};
    tex.width = static_cast<core::i32>(decoded->width);
    tex.height = static_cast<core::i32>(decoded->height);
    tex.revision = revision;
    tex.rgba.resize(pixel_count * kChannels);
    for (core::usize i = 0u; i < pixel_count; ++i) {
        const core::usize base = i * kChannels;
        const auto r = static_cast<core::u32>(decoded->rgba8[base + 0u]);
        const auto g = static_cast<core::u32>(decoded->rgba8[base + 1u]);
        const auto b = static_cast<core::u32>(decoded->rgba8[base + 2u]);
        const auto a = static_cast<core::u32>(decoded->rgba8[base + kAlphaChannel]);
        tex.rgba[base + 0u] = static_cast<core::u8>((r * a + kRoundHalf) / kMaxByte);
        tex.rgba[base + 1u] = static_cast<core::u8>((g * a + kRoundHalf) / kMaxByte);
        tex.rgba[base + 2u] = static_cast<core::u8>((b * a + kRoundHalf) / kMaxByte);
        tex.rgba[base + kAlphaChannel] = static_cast<core::u8>(a);
    }
    return tex;
}

void WritePremulPixel(std::vector<core::u8>& rgba, core::i32 width, core::i32 x, core::i32 y, core::u8 r, core::u8 g,
                      core::u8 b, core::u8 a) noexcept {
    constexpr core::u32 kRoundHalf = 127u;
    constexpr core::u32 kMaxByte = 255u;
    const core::usize base =
        (static_cast<core::usize>(y) * static_cast<core::usize>(width) + static_cast<core::usize>(x)) *
        internal::kRgbaStride;
    rgba[base + 0u] = static_cast<core::u8>((static_cast<core::u32>(r) * a + kRoundHalf) / kMaxByte);
    rgba[base + 1u] = static_cast<core::u8>((static_cast<core::u32>(g) * a + kRoundHalf) / kMaxByte);
    rgba[base + 2u] = static_cast<core::u8>((static_cast<core::u32>(b) * a + kRoundHalf) / kMaxByte);
    rgba[base + 3u] = a;
}

[[nodiscard]] core::Opt<core::Str> ResolveChromeSlotFilename(core::StrView source) {
    if (auto game_slot = ResolveGameUiChromeFilename(source); game_slot.has_value()) return game_slot;
    constexpr core::StrView kChromePrefix = "ui/chrome/";
    const core::usize pos = source.find(kChromePrefix);
    if (pos == core::StrView::npos) return std::nullopt;
    core::StrView tail = source.substr(pos + kChromePrefix.size());
    if (const core::usize q = tail.find_first_of("?#"); q != core::StrView::npos) tail = tail.substr(0u, q);
    if (tail.empty() || tail.contains("..") || tail.contains('/') || tail.contains('\\') || tail.contains('\0')) {
        return std::nullopt;
    }
    if (tail == "window_frame") return core::Str{"window_frame_9slice.png"};
    if (!tail.contains('.')) return core::Str{tail} + ".png";
    return core::Str{tail};
}

void ApplyChromeTextureFlags(core::StrView source, StoredTexture& tex) {
    const auto slot = ResolveChromeSlotFilename(source);
    if (!slot.has_value()) return;
    tex.pixel_art = true;
    tex.repeat = (*slot == "panel_tile.png" || *slot == "dividers.png" || *slot == "hp_ap_gauge.png");
}

[[nodiscard]] StoredTexture MakeChromeTexture(core::StrView source, core::u64 revision, core::i32 w, core::i32 h) {
    StoredTexture t{};
    t.width = w;
    t.height = h;
    t.revision = revision;
    ApplyChromeTextureFlags(source, t);
    t.rgba.assign(static_cast<core::usize>(w) * static_cast<core::usize>(h) * internal::kRgbaStride, 0u);
    return t;
}

[[nodiscard]] StoredTexture SynthesizeWindowFrame9Slice(core::StrView source, core::u64 revision) {
    constexpr core::i32 kDim = 40;
    StoredTexture t = MakeChromeTexture(source, revision, kDim, kDim);
    for (core::i32 y = 0; y < kDim; ++y) {
        for (core::i32 x = 0; x < kDim; ++x) {
            const core::i32 edge = std::min({x, y, kDim - 1 - x, kDim - 1 - y});
            if (edge == 0) {
                WritePremulPixel(t.rgba, kDim, x, y, 24u, 26u, 20u, 255u);
            } else if (edge == 1 || edge == 2) {
                const bool lit = (y < kDim / 2 || x < kDim / 2);
                WritePremulPixel(t.rgba, kDim, x, y, lit ? 186u : 74u, lit ? 180u : 72u, lit ? 140u : 54u, 255u);
            } else if (edge == 3 || edge == 4) {
                WritePremulPixel(t.rgba, kDim, x, y, 136u, 132u, 100u, 255u);
            } else if (edge == 5) {
                WritePremulPixel(t.rgba, kDim, x, y, 74u, 72u, 54u, 255u);
            }
            // Center interior remains transparent so tiled panel_tile renders underneath.
        }
    }
    return t;
}

[[nodiscard]] StoredTexture SynthesizePanelTile(core::StrView source, core::u64 revision) {
    constexpr core::i32 kDim = 16;
    StoredTexture t = MakeChromeTexture(source, revision, kDim, kDim);
    for (core::i32 y = 0; y < kDim; ++y) {
        for (core::i32 x = 0; x < kDim; ++x) {
            const core::i32 h = ((x * 5) + (y * 3)) & 3;
            const core::u8 r = h == 0 ? 23u : (h == 1 ? 35u : 28u);
            const core::u8 g = h == 0 ? 25u : (h == 1 ? 37u : 30u);
            const core::u8 b = h == 0 ? 20u : (h == 1 ? 30u : 24u);
            WritePremulPixel(t.rgba, kDim, x, y, r, g, b, 242u);
        }
    }
    return t;
}

[[nodiscard]] StoredTexture SynthesizeCursorHand(core::StrView source, core::u64 revision) {
    constexpr core::i32 kDim = 16;
    StoredTexture t = MakeChromeTexture(source, revision, kDim, kDim);
    for (core::i32 y = 2; y < kDim - 2; ++y) {
        const core::i32 dist = std::abs(y - 7);
        const core::i32 max_x = std::max(2, 14 - dist * 2);
        for (core::i32 x = 2; x <= max_x; ++x) {
            const bool border = (x == 2 || x == max_x || y == 2 || y == kDim - 3);
            if (border) {
                WritePremulPixel(t.rgba, kDim, x, y, 26u, 28u, 34u, 255u);
            } else {
                WritePremulPixel(t.rgba, kDim, x, y, 246u, 232u, 184u, 255u);
            }
        }
    }
    return t;
}

[[nodiscard]] StoredTexture SynthesizeHpApGauge(core::StrView source, core::u64 revision) {
    constexpr core::i32 kW = 16;
    constexpr core::i32 kH = 12;
    StoredTexture t = MakeChromeTexture(source, revision, kW, kH);
    for (core::i32 y = 0; y < kH; ++y) {
        for (core::i32 x = 0; x < kW; ++x) {
            if (y == 0 || y == kH - 1) {
                WritePremulPixel(t.rgba, kW, x, y, 136u, 132u, 100u, 235u);
            } else {
                WritePremulPixel(t.rgba, kW, x, y, 14u, 16u, 12u, 235u);
            }
        }
    }
    return t;
}

[[nodiscard]] StoredTexture SynthesizeDividers(core::StrView source, core::u64 revision) {
    constexpr core::i32 kW = 16;
    constexpr core::i32 kH = 4;
    StoredTexture t = MakeChromeTexture(source, revision, kW, kH);
    for (core::i32 x = 0; x < kW; ++x) {
        WritePremulPixel(t.rgba, kW, x, 0, 230u, 238u, 252u, 240u);
        WritePremulPixel(t.rgba, kW, x, 1, 110u, 146u, 230u, 240u);
        WritePremulPixel(t.rgba, kW, x, 2, 18u, 36u, 92u, 210u);
    }
    return t;
}

[[nodiscard]] StoredTexture SynthesizeCornerOrnaments(core::StrView source, core::u64 revision) {
    constexpr core::i32 kDim = 32;
    StoredTexture t = MakeChromeTexture(source, revision, kDim, kDim);
    for (core::i32 qy = 0; qy < 2; ++qy) {
        for (core::i32 qx = 0; qx < 2; ++qx) {
            const core::i32 ox = qx * 16;
            const core::i32 oy = qy * 16;
            for (core::i32 i = 0; i < 6; ++i) {
                const core::i32 lx = qx == 0 ? i : (15 - i);
                const core::i32 ly = qy == 0 ? i : (15 - i);
                WritePremulPixel(t.rgba, kDim, ox + lx, oy + (qy == 0 ? 0 : 15), 255u, 236u, 160u, 240u);
                WritePremulPixel(t.rgba, kDim, ox + (qx == 0 ? 0 : 15), oy + ly, 255u, 236u, 160u, 240u);
            }
        }
    }
    return t;
}

[[nodiscard]] StoredTexture SynthesizeIcons8x8(core::StrView source, core::u64 revision) {
    constexpr core::i32 kDim = 16;
    StoredTexture t = MakeChromeTexture(source, revision, kDim, kDim);
    for (core::i32 y = 1; y < 7; ++y) {
        for (core::i32 x = 1; x < 7; ++x) {
            if (std::abs(x - 3) + std::abs(y - 3) <= 2) {
                WritePremulPixel(t.rgba, kDim, x, y, 255u, 230u, 128u, 255u);
            }
        }
    }
    return t;
}

struct ChromeFallbackEntry {
    core::StrView slot;
    StoredTexture (*synthesize)(core::StrView, core::u64);
};

constexpr std::array<ChromeFallbackEntry, 7> kChromeFallbacks = {{
    {"window_frame_9slice.png", &SynthesizeWindowFrame9Slice},
    {"panel_tile.png", &SynthesizePanelTile},
    {"cursor_hand.png", &SynthesizeCursorHand},
    {"hp_ap_gauge.png", &SynthesizeHpApGauge},
    {"dividers.png", &SynthesizeDividers},
    {"corner_ornaments.png", &SynthesizeCornerOrnaments},
    {"icons_8x8.png", &SynthesizeIcons8x8},
}};

[[nodiscard]] core::Opt<StoredTexture> TrySynthesizeChromeFallback(core::StrView source, core::u64 revision) {
    const auto slot = ResolveChromeSlotFilename(source);
    if (!slot.has_value()) return std::nullopt;
    for (const ChromeFallbackEntry& entry : kChromeFallbacks) {
        if (*slot == entry.slot) return entry.synthesize(source, revision);
    }
    return std::nullopt;
}

} // namespace

Rml::TextureHandle RmlRenderBackend::LoadTexture(Rml::Vector2i& texture_dimensions, const Rml::String& source) {
    const core::u64 rev = m_next_texture_revision++;
    if (auto decoded = TryDecodePremulTexture(source, rev); decoded.has_value()) {
        ApplyChromeTextureFlags(source, *decoded);
        texture_dimensions = Rml::Vector2i{decoded->width, decoded->height};
        const core::u64 id = m_next_texture_id++;
        m_textures.emplace(id, std::move(*decoded));
        return static_cast<Rml::TextureHandle>(id);
    }
    if (m_fallback.synthesize != nullptr) {
        OverlayTexture custom{};
        if (m_fallback.synthesize(m_fallback.ctx, source, custom) && custom.width > 0 && custom.height > 0 &&
            !custom.rgba.empty()) {
            StoredTexture tex{
                .width = custom.width,
                .height = custom.height,
                .revision = rev,
                .repeat = custom.repeat,
                .pixel_art = custom.pixel_art,
                .rgba = std::move(custom.rgba),
            };
            texture_dimensions = Rml::Vector2i{tex.width, tex.height};
            const core::u64 id = m_next_texture_id++;
            m_textures.emplace(id, std::move(tex));
            return static_cast<Rml::TextureHandle>(id);
        }
    }
    if (auto fallback = TrySynthesizeChromeFallback(source, rev); fallback.has_value()) {
        texture_dimensions = Rml::Vector2i{fallback->width, fallback->height};
        const core::u64 id = m_next_texture_id++;
        m_textures.emplace(id, std::move(*fallback));
        return static_cast<Rml::TextureHandle>(id);
    }

    texture_dimensions = Rml::Vector2i{1, 1};
    StoredTexture tex{
        .width = 1,
        .height = 1,
        .revision = rev,
        // Missing optional decorators leave the underlying palette visible.
        .rgba = {0u, 0u, 0u, 0u},
    };
    const core::u64 id = m_next_texture_id++;
    m_textures.emplace(id, std::move(tex));
    return static_cast<Rml::TextureHandle>(id);
}

Rml::TextureHandle RmlRenderBackend::GenerateTexture(Rml::Span<const Rml::byte> source,
                                                     Rml::Vector2i source_dimensions) {
    StoredTexture tex{};
    tex.width = std::max(0, source_dimensions.x);
    tex.height = std::max(0, source_dimensions.y);
    tex.revision = m_next_texture_revision++;
    tex.rgba.assign(source.begin(), source.end());
    const core::u64 id = m_next_texture_id++;
    m_textures.emplace(id, std::move(tex));
    return static_cast<Rml::TextureHandle>(id);
}

void RmlRenderBackend::ReleaseTexture(Rml::TextureHandle texture) {
    m_textures.erase(static_cast<core::u64>(texture));
}

void RmlRenderBackend::EnableScissorRegion(bool enable) {
    m_scissor.enabled = enable;
}

void RmlRenderBackend::SetScissorRegion(Rml::Rectanglei region) {
    m_scissor.x = region.Left();
    m_scissor.y = region.Top();
    m_scissor.width = region.Width();
    m_scissor.height = region.Height();
}

void RmlRenderBackend::CollectReferencedTextures(OverlayFrameOutput& out_frame) const {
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
            .repeat = it->second.repeat,
            .pixel_art = it->second.pixel_art,
            .rgba = it->second.rgba,
        });
    }
}

} // namespace client::internal

#endif
