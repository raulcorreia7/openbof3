#include <engine/core/asset_store.hpp>
#include <engine/core/math/pixel_simd.hpp>

#include "renderer_internal.hpp"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstring>
#include <limits>
#include <utility>

namespace client::internal {

namespace {

constexpr f32 kAtlasSmoothstepEps = 1e-6f;
constexpr f32 kSmoothstepCoeffA = 3.0f;

constexpr f32 kOrbFalloff = 4.2f;
constexpr f32 kOrbInnerEdge = 0.18f;

constexpr f32 kStreakBaseWidth = 0.34f;
constexpr f32 kStreakWidthMin = 0.55f;
constexpr f32 kStreakWidthTaper = 0.45f;
constexpr f32 kStreakMinClampWidth = 0.08f;
constexpr f32 kStreakLengthScale = 0.88f;
constexpr f32 kStreakInnerEdge = 0.20f;

constexpr f32 kStarSpikeAlongFalloff = 2.8f;
constexpr f32 kStarSpikeAcrossFalloff = 14.0f;
constexpr f32 kStarCoreFalloff = 9.0f;
constexpr f32 kStarGain = 1.15f;

constexpr f32 kRingOuterHalfWidth = 0.16f;
constexpr f32 kRingOuterInnerEdge = 0.04f;
constexpr f32 kRingOuterRadius = 0.68f;
constexpr f32 kRingInnerHalfWidth = 0.08f;
constexpr f32 kRingInnerInnerEdge = 0.02f;
constexpr f32 kRingInnerRadius = 0.42f;
constexpr f32 kRingInnerGain = 0.45f;

constexpr f32 kDiamondScaleU = 1.25f;
constexpr f32 kDiamondScaleV = 1.05f;
constexpr f32 kDiamondOuterEdge = 0.88f;
constexpr f32 kDiamondInnerEdge = 0.70f;
constexpr f32 kDiamondBaseAlpha = 0.65f;
constexpr f32 kDiamondCoreAlpha = 0.35f;
constexpr f32 kDiamondCoreOuter = 0.75f;
constexpr f32 kDiamondCoreInner = 0.10f;

constexpr f32 kSlashCenterOffsetV = 0.45f;
constexpr f32 kSlashArcRadius = 0.92f;
constexpr f32 kSlashTaperInner = 0.10f;
constexpr f32 kSlashThicknessBase = 0.03f;
constexpr f32 kSlashThicknessTaper = 0.14f;
constexpr f32 kSlashBandInnerRatio = 0.25f;
constexpr f32 kSlashClipTopV = -0.15f;

constexpr f32 kFlameMinWidth = 0.15f;
constexpr f32 kFlameBaseWidth = 0.52f;
constexpr f32 kFlameWidthBase = 0.65f;
constexpr f32 kFlameWidthSlope = 0.55f;
constexpr f32 kFlameOffsetV = 0.10f;
constexpr f32 kFlameScaleV = 0.82f;
constexpr f32 kFlameInnerEdge = 0.22f;

constexpr f32 kLeafOffsetU = 0.35f;
constexpr f32 kLeafScaleV = 0.72f;
constexpr f32 kLeafRadius = 0.85f;
constexpr f32 kLeafSoftness = 0.06f;

constexpr u32 kCellOrb = 0u;
constexpr u32 kCellStreak = 1u;
constexpr u32 kCellStar = 2u;
constexpr u32 kCellRing = 3u;
constexpr u32 kCellDiamond = 4u;
constexpr u32 kCellSlashArc = 5u;
constexpr u32 kCellFlameWisp = 6u;
constexpr u32 kCellLeafPetal = 7u;
constexpr u32 kCellWindWisp = 8u;
constexpr f32 kCellBorderInnerEdge = 0.88f;

[[nodiscard]] f32 AtlasSmoothstep(f32 edge0, f32 edge1, f32 x) noexcept {
    const f32 span = edge1 - edge0;
    if (std::abs(span) < kAtlasSmoothstepEps) return x >= edge1 ? 1.0f : 0.0f;
    const f32 t = std::clamp((x - edge0) / span, 0.0f, 1.0f);
    return t * t * (kSmoothstepCoeffA - 2.0f * t);
}

[[nodiscard]] f32 EvalCellOrb(f32 u, f32 v) noexcept {
    const f32 r = std::sqrt(u * u + v * v);
    return std::exp(-r * r * kOrbFalloff) * AtlasSmoothstep(1.0f, kOrbInnerEdge, r);
}

[[nodiscard]] f32 EvalCellStreak(f32 u, f32 v) noexcept {
    const f32 width = kStreakBaseWidth * (kStreakWidthMin + kStreakWidthTaper * (1.0f - v * 0.5f));
    const f32 du = u / std::max(kStreakMinClampWidth, width);
    const f32 dv = v / kStreakLengthScale;
    return AtlasSmoothstep(1.0f, kStreakInnerEdge, std::sqrt(du * du + dv * dv));
}

[[nodiscard]] f32 EvalCellStar(f32 u, f32 v) noexcept {
    const f32 au = std::abs(u);
    const f32 av = std::abs(v);
    const f32 spike_h = std::exp(-au * kStarSpikeAlongFalloff) * std::exp(-av * kStarSpikeAcrossFalloff);
    const f32 spike_v = std::exp(-av * kStarSpikeAlongFalloff) * std::exp(-au * kStarSpikeAcrossFalloff);
    const f32 core = std::exp(-(u * u + v * v) * kStarCoreFalloff);
    return std::clamp(std::max({core, spike_h, spike_v}) * kStarGain, 0.0f, 1.0f);
}

[[nodiscard]] f32 EvalCellRing(f32 u, f32 v) noexcept {
    const f32 r = std::sqrt(u * u + v * v);
    const f32 outer = AtlasSmoothstep(kRingOuterHalfWidth, kRingOuterInnerEdge, std::abs(r - kRingOuterRadius));
    const f32 inner =
        AtlasSmoothstep(kRingInnerHalfWidth, kRingInnerInnerEdge, std::abs(r - kRingInnerRadius)) * kRingInnerGain;
    return std::clamp(std::max(outer, inner), 0.0f, 1.0f);
}

[[nodiscard]] f32 EvalCellDiamond(f32 u, f32 v) noexcept {
    const f32 d = std::abs(u) * kDiamondScaleU + std::abs(v) * kDiamondScaleV;
    return AtlasSmoothstep(kDiamondOuterEdge, kDiamondInnerEdge, d) *
           (kDiamondBaseAlpha + kDiamondCoreAlpha * AtlasSmoothstep(kDiamondCoreOuter, kDiamondCoreInner, d));
}

[[nodiscard]] f32 EvalCellSlashArc(f32 u, f32 v) noexcept {
    const f32 dv = v - kSlashCenterOffsetV;
    const f32 r_arc = std::sqrt(u * u + dv * dv);
    const f32 band = std::abs(r_arc - kSlashArcRadius);
    const f32 taper = AtlasSmoothstep(kSlashArcRadius, kSlashTaperInner, std::abs(u));
    const f32 thickness = kSlashThicknessBase + kSlashThicknessTaper * taper;
    return AtlasSmoothstep(thickness, thickness * kSlashBandInnerRatio, band) * taper *
           AtlasSmoothstep(kSlashCenterOffsetV, kSlashClipTopV, v);
}

[[nodiscard]] f32 EvalCellFlameWisp(f32 u, f32 v) noexcept {
    const f32 width = std::max(kFlameMinWidth, kFlameBaseWidth * (kFlameWidthBase + kFlameWidthSlope * v));
    const f32 su = u / width;
    const f32 sv = (v - kFlameOffsetV) / kFlameScaleV;
    return AtlasSmoothstep(1.0f, kFlameInnerEdge, std::sqrt(su * su + sv * sv));
}

[[nodiscard]] f32 EvalCellLeafPetal(f32 u, f32 v) noexcept {
    const f32 au = std::abs(u) + kLeafOffsetU;
    const f32 av = std::abs(v) * kLeafScaleV;
    const f32 d = std::sqrt(au * au + av * av) - kLeafRadius;
    return AtlasSmoothstep(kLeafSoftness, -kLeafSoftness, d);
}

[[nodiscard]] f32 EvalCellWindWisp(f32 u, f32 v) noexcept {
    constexpr f32 kWispCurveAmp = 0.22f;
    constexpr f32 kWispCurveFreq = 2.8f;
    constexpr f32 kWispSubAmp = 0.06f;
    constexpr f32 kWispSubFreq = 5.2f;
    constexpr f32 kWispEnvOuter = 0.96f;
    constexpr f32 kWispEnvInner = 0.10f;
    constexpr f32 kWispTipFade = 0.34f;
    constexpr f32 kWispBaseThick = 0.022f;
    constexpr f32 kWispPeakThick = 0.092f;
    constexpr f32 kWispCoreRatio = 0.22f;
    constexpr f32 kFilamentAmp = 0.14f;
    constexpr f32 kFilamentFreq = 2.3f;
    constexpr f32 kFilamentPhase = 0.75f;
    constexpr f32 kFilamentOuter = 0.048f;
    constexpr f32 kFilamentInner = 0.012f;
    constexpr f32 kFilamentGain = 0.42f;
    const f32 env_u = AtlasSmoothstep(kWispEnvOuter, kWispEnvInner, std::abs(u));
    const f32 tip_fade = AtlasSmoothstep(0.0f, kWispTipFade, env_u);
    const f32 curve_v = kWispCurveAmp * std::sin(u * kWispCurveFreq) + kWispSubAmp * std::cos(u * kWispSubFreq);
    const f32 thickness = kWispBaseThick + kWispPeakThick * env_u * env_u;
    const f32 main_ribbon = AtlasSmoothstep(thickness, thickness * kWispCoreRatio, std::abs(v - curve_v)) * tip_fade;
    const f32 curve2 = -kFilamentAmp * std::sin(u * kFilamentFreq + kFilamentPhase);
    const f32 filament =
        AtlasSmoothstep(kFilamentOuter, kFilamentInner, std::abs(v - curve2)) * tip_fade * kFilamentGain;
    return std::clamp(std::max(main_ribbon, filament), 0.0f, 1.0f);
}

[[nodiscard]] f32 EvalParticleAtlasCellAlpha(u32 cell, f32 u, f32 v) noexcept {
    f32 a = 0.0f;
    switch (cell) {
    case kCellOrb:
        a = EvalCellOrb(u, v);
        break;
    case kCellStreak:
        a = EvalCellStreak(u, v);
        break;
    case kCellStar:
        a = EvalCellStar(u, v);
        break;
    case kCellRing:
        a = EvalCellRing(u, v);
        break;
    case kCellDiamond:
        a = EvalCellDiamond(u, v);
        break;
    case kCellSlashArc:
        a = EvalCellSlashArc(u, v);
        break;
    case kCellFlameWisp:
        a = EvalCellFlameWisp(u, v);
        break;
    case kCellLeafPetal:
        a = EvalCellLeafPetal(u, v);
        break;
    case kCellWindWisp:
        a = EvalCellWindWisp(u, v);
        break;
    default:
        a = EvalCellOrb(u, v);
        break;
    }
    const f32 border = AtlasSmoothstep(1.0f, kCellBorderInnerEdge, std::max(std::abs(u), std::abs(v)));
    return std::clamp(a * border, 0.0f, 1.0f);
}

[[nodiscard]] bool ValidTextureChain(UVec2 extent, ByteSpan data, TextureFormat format,
                                     Span<const core::DecodedTextureMip> mips) noexcept {
    constexpr u32 kRgbaBytesPerPixel = 4u;
    constexpr u32 kR8BytesPerPixel = 1u;
    const u32 bpp = format == TextureFormat::R8Unorm ? kR8BytesPerPixel : kRgbaBytesPerPixel;
    const u64 pixels = u64{extent.x} * extent.y;
    if (pixels == 0u || pixels > std::numeric_limits<u32>::max() / bpp || pixels * bpp != data.size()) return false;
    if (mips.empty()) return true;
    if (format != TextureFormat::RGBA8Unorm ||
        std::cmp_greater_equal(mips.size(), std::bit_width(std::max(extent.x, extent.y)))) {
        return false;
    }
    for (const auto& mip : mips) {
        extent = {std::max(1u, extent.x / 2u), std::max(1u, extent.y / 2u)};
        if (mip.width != extent.x || mip.height != extent.y || mip.rgba8.size() != extent.x * extent.y * bpp) {
            return false;
        }
    }
    return true;
}

} // namespace

void BuildProceduralParticleAtlasRgba8(std::vector<byte>& out_rgba, u32& out_w, u32& out_h) {
    constexpr usize kRgbaBytes = 4u;
    constexpr usize kAlphaOffset = 3u;
    constexpr byte kOpaqueChannel{255u};
    constexpr f32 kCellSizeF = static_cast<f32>(kParticleAtlasCellSize);
    constexpr f32 kByteScale = 255.0f;
    out_w = kParticleAtlasWidth;
    out_h = kParticleAtlasHeight;
    out_rgba.assign(static_cast<usize>(out_w) * out_h * kRgbaBytes, byte{0u});

    for (u32 cell = 0u; cell < kParticleAtlasCols * kParticleAtlasRows; ++cell) {
        const u32 ox = (cell % kParticleAtlasCols) * kParticleAtlasCellSize;
        const u32 oy = (cell / kParticleAtlasCols) * kParticleAtlasCellSize;
        for (u32 py = 0u; py < kParticleAtlasCellSize; ++py) {
            const f32 v = ((static_cast<f32>(py) + 0.5f) / kCellSizeF) * 2.0f - 1.0f;
            for (u32 px = 0u; px < kParticleAtlasCellSize; ++px) {
                const f32 u = ((static_cast<f32>(px) + 0.5f) / kCellSizeF) * 2.0f - 1.0f;
                const f32 alpha = EvalParticleAtlasCellAlpha(cell, u, v);
                const u8 a_u8 = static_cast<u8>(std::clamp(std::round(alpha * kByteScale), 0.0f, kByteScale));
                const usize off = (static_cast<usize>(oy + py) * out_w + (ox + px)) * kRgbaBytes;
                out_rgba[off] = kOpaqueChannel;
                out_rgba[off + 1u] = kOpaqueChannel;
                out_rgba[off + 2u] = kOpaqueChannel;
                out_rgba[off + kAlphaOffset] = static_cast<byte>(a_u8);
            }
        }
    }
}

bool Texture::Resize(Device& device, UVec2 extent, bool target, TextureFormat next_format, u32 levels) {
    if (handle && size == extent && format == next_format && mip_levels == levels) return true;
    if (handle) device.DestroyTexture(handle);
    cached_key = {};
    handle =
        device.CreateTexture({extent.x, extent.y, levels, next_format, target ? "capture" : "image", target, !target});
    if (!device.Valid(handle)) {
        handle = {};
        size = {};
        format = next_format;
        return false;
    }
    size = extent;
    format = next_format;
    mip_levels = levels;
    return true;
}

bool Texture::UploadAsset(Device& device, TextureAssetKey key, UVec2 extent, ByteSpan data, TextureFormat next_format,
                          Span<const core::DecodedTextureMip> additional_mips) {
    if (!ValidTextureChain(extent, data, next_format, additional_mips)) return false;
    const auto levels = 1u + static_cast<u32>(additional_mips.size());
    if (key.Valid() && handle && size == extent && format == next_format && cached_key == key && mip_levels == levels) {
        return true;
    }
    if (!Resize(device, extent, false, next_format, levels)) return false;
    cached_key = {};
    const bool ok = next_format == TextureFormat::R8Unorm ? device.UploadTextureR8(handle, data)
                                                          : device.UploadTextureRgba8(handle, data);
    if (!ok) return false;
    u32 level = 1u;
    for (const auto& mip : additional_mips) {
        if (!device.UploadTextureRegionRgba8(handle, {0u, 0u, mip.width, mip.height, level}, mip.rgba8)) return false;
        ++level;
    }
    cached_key = key;
    return true;
}

bool Texture::Upload(Device& device, const sim::RenderImage& image) {
    // Only skip GPU upload when RenderImage supplies an explicit (asset_id, revision) key.
    const ByteSpan data = image.view.empty() ? ByteSpan{image.rgba} : image.view;
    const TextureAssetKey key{image.asset_id, image.revision};
    if (!UploadAsset(device, key, {image.width, image.height}, data, TextureFormat::RGBA8Unorm)) return false;
    repeat = image.repeat;
    pixel_art = image.pixel_art;
    return true;
}

void WorldTextureSlot::Release(Device& device) {
    if (texture.handle) device.DestroyTexture(texture.handle);
    for (const auto& row : rows) {
        if (row.texture.handle) device.DestroyTexture(row.texture.handle);
    }
    *this = {};
}

TextureHandle LookupWorldTexture(const WorldTextureMap& map, u64 id, UVec2* out_size, PaletteBinding palette) noexcept {
    if (id == 0u) return {};
    const auto it = map.find(id);
    if (it == map.end()) return {};
    const auto& slot = it->second;
    const Texture* texture = &slot.texture;
    if (!slot.rows.empty()) {
        const auto row = std::ranges::find(slot.rows, palette, &IndexedTextureRow::binding);
        if (row == slot.rows.end()) return {};
        texture = &row->texture;
    }
    if (out_size != nullptr) *out_size = texture->size;
    return texture->handle;
}

namespace {

constexpr usize kCompactPaletteWidth = 16u;
constexpr usize kPaletteWidth = 256u;
constexpr usize kRgbaStride = 4u;

[[nodiscard]] Span<const u32> PaletteColors(const sim::RenderFrameOutput& frame, PaletteBinding binding, u8 format) {
    const auto it = std::ranges::find(frame.palettes, binding.id, &std::pair<u64, std::vector<u32>>::first);
    if (it == frame.palettes.end()) return {};
    const Span<const u32> colors{it->second};
    const usize width = format == contract::kTextureFormatR8Indexed16 ? kCompactPaletteWidth : kPaletteWidth;
    const usize start = static_cast<usize>(binding.row) * width;
    if (start >= colors.size()) return {};
    return colors.subspan(start, std::min(width, colors.size() - start));
}

void ExpandPalette(const sim::SceneTexture& src, Span<const u32> colors, std::vector<byte>& pixels) {
    // The SIMD gather always addresses a full byte. Missing entries in a compact palette are transparent.
    std::array<u32, kPaletteWidth> table{};
    std::ranges::copy(colors, table.begin());
    const auto layout = sim::TextureLayout(src);
    const usize count = static_cast<usize>(src.width) * src.height;
    pixels.resize(count * kRgbaStride);
    const auto* indices = reinterpret_cast<const u8*>(src.rgba8.data());
    auto* rgba = reinterpret_cast<u8*>(pixels.data());
    if (layout.pitch == layout.row_bytes) {
        core::ExpandClut8ToRgba8(indices, table.data(), rgba, count);
        return;
    }
    for (usize y = 0u; y < src.height; ++y) {
        core::ExpandClut8ToRgba8(indices + y * layout.pitch, table.data(), rgba + y * src.width * kRgbaStride,
                                 src.width);
    }
}

[[nodiscard]] bool SameImage(const Texture& texture, const sim::SceneTexture& src) noexcept {
    return texture.handle && texture.size == UVec2{src.width, src.height} &&
           texture.cached_key == TextureAssetKey{src.id, src.revision};
}

struct WorldTextureSync {
    Device& device;
    WorldTextureMap& cache;
    const sim::RenderFrameOutput& frame;
    std::vector<byte> pixels{};
    bool has_indexed = false;
    TextureSync result = TextureSync::Unchanged;

    [[nodiscard]] bool UploadColor(Texture& texture, const sim::SceneTexture& src, sim::SceneTextureLayout layout) {
        if (SameImage(texture, src)) return true;
        ByteSpan data{src.rgba8};
        if (layout.pitch != layout.row_bytes) {
            pixels.resize(layout.row_bytes * src.height);
            for (usize y = 0u; y < src.height; ++y) {
                std::memcpy(pixels.data() + y * layout.row_bytes, data.data() + y * layout.pitch, layout.row_bytes);
            }
            data = pixels;
        }
        result = TextureSync::Uploaded;
        return texture.UploadAsset(device, {src.id, src.revision}, {src.width, src.height}, data);
    }

    [[nodiscard]] bool Stage(usize index) {
        const auto& src = frame.textures[index];
        const auto layout = sim::TextureLayout(src);
        if (layout.byte_count == 0u || layout.byte_count != src.rgba8.size() ||
            static_cast<u64>(src.width) * src.height > std::numeric_limits<u32>::max() / kRgbaStride) {
            return false;
        }
        auto& slot = cache[src.id];
        if (src.format == contract::kTextureFormatRGBA8) {
            if (!slot.rows.empty()) slot.Release(device);
            if (!UploadColor(slot.texture, src, layout)) return false;
        } else {
            if (slot.texture.handle) slot.Release(device);
            has_indexed = true;
            slot.upload_index = index;
            for (auto& row : slot.rows) row.used = false;
        }
        slot.revision = src.revision;
        slot.nearest = src.nearest;
        return true;
    }

    [[nodiscard]] bool Bind(u64 id, PaletteBinding binding) {
        const auto it = cache.find(id);
        if (it == cache.end() || it->second.texture.handle) return true;
        auto& slot = it->second;
        auto row = std::ranges::find(slot.rows, binding, &IndexedTextureRow::binding);
        if (row != slot.rows.end() && row->used) return true;
        if (slot.upload_index >= frame.textures.size()) return false;
        const auto& src = frame.textures[slot.upload_index];
        if (src.id != id) return false;
        const auto colors = PaletteColors(frame, binding, src.format);
        if (colors.empty()) return false;
        if (row == slot.rows.end()) {
            slot.rows.emplace_back().binding = binding;
            row = std::prev(slot.rows.end());
        }
        row->used = true;
        if (SameImage(row->texture, src) && std::ranges::equal(row->colors, colors)) return true;
        ExpandPalette(src, colors, pixels);
        // A palette edit can change the image without changing the source index plane's revision.
        row->texture.cached_key = {};
        if (!row->texture.UploadAsset(device, {src.id, src.revision}, {src.width, src.height}, pixels)) return false;
        result = TextureSync::Uploaded;
        row->colors.assign(colors.begin(), colors.end());
        return true;
    }

    [[nodiscard]] bool BindDraws(const sim::HostBridge* bridge) {
        const auto bind = [&](const auto& draw) { return Bind(draw.texture_id, {draw.palette_id, draw.palette_row}); };
        if (!std::ranges::all_of(frame.world_meshes, bind) || !std::ranges::all_of(frame.world_sprites, bind))
            return false;
        if (bridge == nullptr) return true;
        return std::ranges::all_of(frame.retained_mesh_draws, [&](const sim::RetainedMeshDrawCmd& draw) {
            const auto it = bridge->retained_meshes.find(draw.mesh_handle);
            if (it == bridge->retained_meshes.end()) return true;
            const auto& mesh = it->second;
            const PaletteBinding palette{mesh.palette_id, mesh.palette_row};
            return Bind(mesh.texture_id, palette.ForDraw(draw));
        });
    }
};

void EvictAbsentTextures(Device& device, WorldTextureMap& cache, Span<const sim::SceneTexture> uploads) {
    for (const auto& src : uploads) {
        if (src.id == 0u || src.width == 0u || src.height == 0u) continue;
        if (auto it = cache.find(src.id); it != cache.end()) it->second.seen = true;
    }
    for (auto it = cache.begin(); it != cache.end();) {
        if (!it->second.seen) {
            it->second.Release(device);
            it = cache.erase(it);
        } else {
            it->second.seen = false;
            ++it;
        }
    }
}

} // namespace

TextureSync SyncWorldTextures(Device& device, WorldTextureMap& cache, const sim::RenderFrameOutput& frame,
                              const sim::HostBridge* retained_bridge) {
    WorldTextureSync sync{device, cache, frame};
    usize valid_count = 0u;
    for (usize i = 0u; i < frame.textures.size(); ++i) {
        const auto& src = frame.textures[i];
        if (src.id == 0u || src.width == 0u || src.height == 0u) continue;
        if (!sync.Stage(i)) return TextureSync::Failed;
        ++valid_count;
    }
    if (cache.size() > valid_count) EvictAbsentTextures(device, cache, frame.textures);
    if (!sync.has_indexed) return sync.result;
    if (!sync.BindDraws(retained_bridge)) return TextureSync::Failed;
    for (auto& [id, slot] : cache) {
        std::erase_if(slot.rows, [&](const IndexedTextureRow& row) {
            if (row.used) return false;
            if (row.texture.handle) device.DestroyTexture(row.texture.handle);
            return true;
        });
    }
    return sync.result;
}

} // namespace client::internal
