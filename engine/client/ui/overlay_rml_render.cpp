#include <engine/core/format_adapters.hpp>
#include <engine/core/log/log.hpp>

#include "overlay_rml_internal.hpp"

#include <RmlUi/Core/Core.h>
#include <RmlUi/Core/FileInterface.h>
#include <algorithm>
#include <cmath>
#include <cstring>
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
    m_transform.reset();
    m_frame = &out_frame;
    // Keep the previous atlas storage until the new command list selects its textures.
    m_frame->vertices.clear();
    m_frame->indices.clear();
    m_frame->commands.clear();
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

// Keep normalized capture coordinates while letting the sampler repeat a single continuous quad.
// Splitting at tile edges changes interpolation at exactly centered nearest-neighbor samples.
void NormalizeTiledQuad(StoredGeometry& geom) {
    const auto [left, right] = std::ranges::minmax_element(geom.vertices, {}, &OverlayVertex::u);
    const auto [top, bottom] = std::ranges::minmax_element(geom.vertices, {}, &OverlayVertex::v);
    if (left->u >= 0.0f && top->v >= 0.0f && right->u <= 1.0f && bottom->v <= 1.0f) return;
    // Shift only negative origins. Wrapping a positive origin before interpolation
    // changes nearest sampling at texel boundaries on fractional pixel scales.
    const auto u = std::min(0.0f, std::floor(left->u));
    const auto v = std::min(0.0f, std::floor(top->v));
    geom.uv_scale = {std::max(1.0f, right->u - u), std::max(1.0f, bottom->v - v)};
    for (auto& vertex : geom.vertices) {
        vertex.u = (vertex.u - u) / geom.uv_scale.x;
        vertex.v = (vertex.v - v) / geom.uv_scale.y;
    }
}

} // namespace

Rml::CompiledGeometryHandle RmlRenderBackend::CompileGeometry(Rml::Span<const Rml::Vertex> vertices,
                                                              Rml::Span<const int> indices) {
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
    constexpr core::usize kQuadVertices = 4u;
    constexpr core::usize kQuadIndices = 6u;
    if (vertices.size() == kQuadVertices && indices.size() == kQuadIndices) NormalizeTiledQuad(geom);
    geom.indices.reserve(indices.size());
    for (const int idx : indices) {
        geom.indices.push_back(idx >= 0 ? static_cast<core::u32>(idx) : 0u);
    }
    const core::u64 id = m_next_geometry_id++;
    m_geometries.emplace(id, std::move(geom));
    return static_cast<Rml::CompiledGeometryHandle>(id);
}

void RmlRenderBackend::SetTransform(const Rml::Matrix4f* transform) {
    if (transform)
        m_transform = *transform;
    else
        m_transform.reset();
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
    cmd.scissor = m_scissor;
    if (auto tex = m_textures.find(cmd.texture_id); tex != m_textures.end()) {
        cmd.u_scale = geom.uv_scale.x;
        cmd.v_scale = geom.uv_scale.y;
        cmd.blend_state = tex->second.blend;
        if (cmd.blend_state == rhi::BlendState::Alpha) cmd.opacity = 0.5f;
    }
    cmd.vertex_offset = m_frame->vertices.size();
    cmd.vertex_count = geom.vertices.size();
    cmd.index_offset = m_frame->indices.size();
    cmd.index_count = geom.indices.size();

    auto& vertices = m_frame->vertices;
    if (m_transform) {
        std::ranges::transform(geom.vertices, std::back_inserter(vertices), [&](OverlayVertex v) {
            const auto p = *m_transform * Rml::Vector4f(v.x + translation.x, v.y + translation.y, 0.f, 1.f);
            v.x = p.x;
            v.y = p.y;
            return v;
        });
    } else {
        cmd.translate_x = translation.x;
        cmd.translate_y = translation.y;
        vertices.insert(vertices.end(), geom.vertices.begin(), geom.vertices.end());
    }
    m_frame->indices.insert(m_frame->indices.end(), geom.indices.begin(), geom.indices.end());
    m_frame->commands.push_back(cmd);
}

void RmlRenderBackend::ReleaseGeometry(Rml::CompiledGeometryHandle geometry) {
    m_geometries.erase(static_cast<core::u64>(geometry));
}

namespace {

[[nodiscard]] core::Opt<StoredTexture> TryDecodeTexture(const Rml::String& source, core::u64 revision) {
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
    // Both native blend modes use straight alpha. Half intensity stays exact in the vertex opacity.
    const bool additive = source.ends_with("?blend=add");
    if ((additive || source.ends_with("?blend=half")) && ResolveGameUiChromeFilename(source)) {
        tex.blend = additive ? rhi::BlendState::Additive : rhi::BlendState::Alpha;
        std::memcpy(tex.rgba.data(), decoded->rgba8.data(), tex.rgba.size());
        return tex;
    }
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

constexpr core::u8 kShadow = 24;
constexpr core::u8 kDarkTrim = 70;
constexpr core::u8 kTrim = 130;
constexpr core::u8 kLightTrim = 178;
constexpr core::u8 kInk = 232;
constexpr core::u8 kOpaque = 255;

void WriteChromePixel(StoredTexture& image, core::i32 x, core::i32 y, core::u8 gray, core::u8 alpha = kOpaque) {
    constexpr core::u32 kHalf = kOpaque / 2u;
    const auto offset = static_cast<core::usize>(y * image.width + x) * internal::kRgbaStride;
    const auto value = static_cast<core::u8>((static_cast<core::u32>(gray) * alpha + kHalf) / kOpaque);
    std::fill_n(image.rgba.data() + offset, internal::kRgbaStride - 1u, value);
    image.rgba[offset + internal::kRgbaStride - 1u] = alpha;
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

// Added controls opt into a BT.601 luma mask without changing the original atlas.
void NeutralizeChrome(core::StrView source, StoredTexture& tex) {
    if (!source.ends_with("?tone=neutral") || !ResolveGameUiChromeFilename(source)) return;
    constexpr core::u32 kRed = 77;
    constexpr core::u32 kGreen = 150;
    constexpr core::u32 kBlue = 29;
    constexpr auto kScale = kRed + kGreen + kBlue;
    auto& pixels = tex.rgba;
    for (core::usize i = 0u; i + internal::kRgbaStride <= pixels.size(); i += internal::kRgbaStride) {
        const auto gray = static_cast<core::u8>(
            (kRed * pixels[i] + kGreen * pixels[i + 1u] + kBlue * pixels[i + 2u] + kScale / 2u) / kScale);
        pixels[i] = pixels[i + 1u] = pixels[i + 2u] = gray;
    }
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
            const bool lit = y < kDim / 2 || x < kDim / 2;
            const auto trim = lit ? kLightTrim : kDarkTrim;
            const std::array bands{kShadow, trim, trim, kTrim, kTrim, kDarkTrim};
            if (std::cmp_less(edge, bands.size())) WriteChromePixel(t, x, y, bands[static_cast<core::usize>(edge)]);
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
            constexpr std::array<core::u8, 4> kWeave{24, 36, 29, 29};
            constexpr core::u8 kTileOpacity = 242;
            const auto phase = static_cast<core::usize>(x + kDim - y) % kWeave.size();
            WriteChromePixel(t, x, y, kWeave[phase], kTileOpacity);
        }
    }
    return t;
}

[[nodiscard]] StoredTexture SynthesizeCursorHand(core::StrView source, core::u64 revision) {
    constexpr core::i32 kDim = 16;
    StoredTexture t = MakeChromeTexture(source, revision, kDim, kDim);
    constexpr auto kCentre = kDim / 2 - 1;
    constexpr auto kTip = kDim - 2;
    for (core::i32 y = 2; y < kTip; ++y) {
        const core::i32 max_x = std::max(2, kTip - std::abs(y - kCentre) * 2);
        for (core::i32 x = 2; x <= max_x; ++x) {
            WriteChromePixel(t, x, y, x == 2 || x == max_x ? kShadow : kInk);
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
            constexpr core::u8 kGaugeOpacity = 235;
            constexpr core::u8 kWell = 15;
            WriteChromePixel(t, x, y, y == 0 || y == kH - 1 ? kTrim : kWell, kGaugeOpacity);
        }
    }
    return t;
}

[[nodiscard]] StoredTexture SynthesizeDividers(core::StrView source, core::u64 revision) {
    constexpr core::i32 kW = 16;
    constexpr core::i32 kH = 4;
    StoredTexture t = MakeChromeTexture(source, revision, kW, kH);
    for (core::i32 x = 0; x < kW; ++x) {
        constexpr core::u8 kLineOpacity = 240;
        constexpr core::u8 kShadeOpacity = 210;
        WriteChromePixel(t, x, 0, kInk, kLineOpacity);
        WriteChromePixel(t, x, 1, kTrim, kLineOpacity);
        WriteChromePixel(t, x, 2, kShadow, kShadeOpacity);
    }
    return t;
}

[[nodiscard]] StoredTexture SynthesizeCornerOrnaments(core::StrView source, core::u64 revision) {
    constexpr core::i32 kDim = 32;
    StoredTexture t = MakeChromeTexture(source, revision, kDim, kDim);
    constexpr core::i32 kArm = 6;
    constexpr core::u8 kOpacity = 240;
    for (const auto x : {0, kDim - 1}) {
        for (const auto y : {0, kDim - 1}) {
            for (core::i32 i = 0; i < kArm; ++i) {
                WriteChromePixel(t, x == 0 ? i : x - i, y, kInk, kOpacity);
                WriteChromePixel(t, x, y == 0 ? i : y - i, kInk, kOpacity);
            }
        }
    }
    return t;
}

[[nodiscard]] StoredTexture SynthesizeIcons8x8(core::StrView source, core::u64 revision) {
    constexpr core::i32 kDim = 16;
    StoredTexture t = MakeChromeTexture(source, revision, kDim, kDim);
    constexpr core::i32 kCentre = 3;
    constexpr core::i32 kRadius = 2;
    for (core::i32 y = -kRadius; y <= kRadius; ++y) {
        for (core::i32 x = -kRadius; x <= kRadius; ++x) {
            if (std::abs(x) + std::abs(y) <= kRadius) WriteChromePixel(t, x + kCentre, y + kCentre, kInk);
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
    if (auto decoded = TryDecodeTexture(source, rev); decoded.has_value()) {
        ApplyChromeTextureFlags(source, *decoded);
        NeutralizeChrome(source, *decoded);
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
            NeutralizeChrome(source, tex);
            texture_dimensions = Rml::Vector2i{tex.width, tex.height};
            const core::u64 id = m_next_texture_id++;
            m_textures.emplace(id, std::move(tex));
            return static_cast<Rml::TextureHandle>(id);
        }
    }
    if (auto fallback = TrySynthesizeChromeFallback(source, rev); fallback.has_value()) {
        NeutralizeChrome(source, *fallback);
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
    auto previous = std::exchange(out_frame.textures, {});
    out_frame.textures.reserve(previous.size());
    ankerl::unordered_dense::map<core::u64, OverlayTexture*> slots{};
    for (auto& tex : previous) slots.emplace(tex.id, &tex);
    for (const OverlayDrawCommand& cmd : out_frame.commands) {
        if (cmd.texture_id == 0u) continue;
        // A null slot marks an already emitted texture, including newly loaded atlases.
        const auto [slot, inserted] = slots.try_emplace(cmd.texture_id, nullptr);
        auto* cached = std::exchange(slot->second, nullptr);
        if (!inserted && !cached) continue;
        const auto it = m_textures.find(cmd.texture_id);
        if (it == m_textures.end()) continue;
        if (cached && cached->revision == it->second.revision) {
            out_frame.textures.push_back(std::move(*cached));
            continue;
        }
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
