#include <engine/core/checked.hpp>

#include "renderer_internal.hpp"

#include <algorithm>
#include <cmath>
#include <limits>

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

bool Texture::Resize(Device& device, UVec2 extent, bool target, TextureFormat next_format) {
    if (handle && size == extent && format == next_format) return true;
    if (handle) device.DestroyTexture(handle);
    cached_key = {};
    handle = device.CreateTexture({extent.x, extent.y, 1, next_format, target ? "capture" : "image", target, !target});
    if (!device.Valid(handle)) {
        handle = {};
        size = {};
        format = next_format;
        return false;
    }
    size = extent;
    format = next_format;
    return true;
}

bool Texture::UploadAsset(Device& device, TextureAssetKey key, UVec2 extent, ByteSpan data, TextureFormat next_format) {
    constexpr u32 kRgbaBytesPerPixel = 4u;
    constexpr u32 kR8BytesPerPixel = 1u;
    const u32 bpp = next_format == TextureFormat::R8Unorm ? kR8BytesPerPixel : kRgbaBytesPerPixel;
    const auto pixels = core::CheckedMul(u64{extent.x}, u64{extent.y});
    if (!pixels || *pixels == 0u) return false;
    const auto expected = core::CheckedMul(*pixels, u64{bpp});
    if (!expected || *expected > std::numeric_limits<u32>::max() || data.size() != static_cast<usize>(*expected)) {
        return false;
    }
    if (key.Valid() && handle && size == extent && format == next_format && cached_key == key) {
        return true;
    }
    if (!Resize(device, extent, false, next_format)) return false;
    const bool ok = next_format == TextureFormat::R8Unorm ? device.UploadTextureR8(handle, data)
                                                          : device.UploadTextureRgba8(handle, data);
    if (!ok) {
        cached_key = {};
        return false;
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

} // namespace client::internal
