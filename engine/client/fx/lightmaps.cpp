#include <engine/client/lightmaps.hpp>
#include <engine/core/format/format.hpp>
#include <engine/core/format_adapters.hpp>
#include <engine/core/io/path.hpp>
#include <engine/core/platform/files.hpp>
#include <engine/core/utf8.hpp>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <limits>
#include <memory>

namespace client {
namespace {

namespace fs = std::filesystem;

constexpr StrView kDiffuseLmSuffix = "_lm.png";
constexpr StrView kDirectionalLmSuffix = "_lmdir.png";
constexpr f32 kByteScale = 255.0f;
constexpr f32 kInvByte = 1.0f / kByteScale;
constexpr f32 kMinRgbmRange = 0.001f;
constexpr f32 kMinMultiplier = 1e-6f;
constexpr f32 kDirModulationScale = 1.25f;
constexpr f32 kDirModulationBias = 0.375f;
constexpr usize kChannelA = 3u;
constexpr long kMaxByteLong = 255L;

[[nodiscard]] const core::format::Registry& ImageRegistry() {
    static const core::format::Registry registry = [] {
        core::format::Registry reg;
        core::format::RegisterStandard(reg);
        return reg;
    }();
    return registry;
}

[[nodiscard]] bool SplitDirAndStem(StrView normalized, StrView& out_dir, StrView& out_stem) noexcept {
    const usize slash = normalized.rfind('/');
    const StrView filename = (slash != StrView::npos) ? normalized.substr(slash + 1u) : normalized;
    out_dir = (slash != StrView::npos) ? normalized.substr(0u, slash + 1u) : StrView{};
    const usize dot = filename.rfind('.');
    out_stem = (dot != StrView::npos && dot > 0u) ? filename.substr(0u, dot) : filename;
    return !out_stem.empty();
}

[[nodiscard]] bool ValidatePixelCount(u32 w, u32 h, usize& out_pixels) noexcept {
    if (w == 0u || h == 0u) return false;
    const u64 total = static_cast<u64>(w) * h;
    if (total > static_cast<u64>(std::numeric_limits<usize>::max() / kRgbmChannelCount)) return false;
    out_pixels = static_cast<usize>(total);
    return true;
}

[[nodiscard]] Opt<std::vector<u8>> DecodePngRgba8(core::ByteSpan bytes, u32& out_w, u32& out_h) {
    const auto payload = ImageRegistry().Decode(core::kFormatPng, bytes);
    if (!payload.has_value() || payload->custom == nullptr) return std::nullopt;
    const auto decoded = std::static_pointer_cast<const core::DecodedImage>(payload->custom);
    usize pixels = 0u;
    if (!ValidatePixelCount(decoded->width, decoded->height, pixels)) return std::nullopt;
    const usize expected = pixels * kRgbmChannelCount;
    if (decoded->rgba8.size() != expected) return std::nullopt;
    out_w = decoded->width;
    out_h = decoded->height;
    std::vector<u8> out(expected);
    std::memcpy(out.data(), decoded->rgba8.data(), expected);
    return out;
}

[[nodiscard]] Opt<std::vector<u8>> LoadSidecarBytes(const io::Vfs& vfs, StrView path, bool from_dev, usize max_bytes) {
    if (max_bytes == 0u) return std::nullopt;
    if (from_dev) {
        std::error_code ec;
        const fs::path fs_path = core::PathFromUtf8(path);
        if (!fs::is_regular_file(fs_path, ec) || ec) return std::nullopt;
        const auto size = fs::file_size(fs_path, ec);
        if (ec || size == 0u || size > static_cast<u64>(max_bytes)) return std::nullopt;
        const Str content = platform::ReadFile(fs_path, max_bytes);
        std::vector<u8> out(content.size());
        std::memcpy(out.data(), content.data(), content.size());
        return out;
    }
    const auto file = vfs.Open(path);
    if (!file.has_value() || *file == nullptr) return std::nullopt;
    const u64 file_size = (*file)->size();
    if (file_size == 0u || file_size > static_cast<u64>(max_bytes)) return std::nullopt;
    std::vector<u8> out(static_cast<usize>(file_size));
    const core::MutByteSpan span{reinterpret_cast<core::byte*>(out.data()), out.size()};
    return io::ReadExact(**file, 0u, span).has_value() ? Opt<std::vector<u8>>{std::move(out)} : std::nullopt;
}

void ResolveOneSidecar(const io::Vfs& vfs, StrView dev_dir, StrView rel_path, Opt<Str>& out_path, bool& out_from_dev) {
    out_path = std::nullopt;
    out_from_dev = false;
    if (!dev_dir.empty()) {
        const fs::path candidate = core::PathFromUtf8(dev_dir) / core::PathFromUtf8(rel_path);
        std::error_code ec;
        if (fs::exists(candidate, ec) && !ec && fs::is_regular_file(candidate, ec) && !ec) {
            out_path = core::PathToUtf8(candidate);
            out_from_dev = true;
            return;
        }
    }
    if (const auto info = vfs.Stat(rel_path); info.has_value() && !info->directory) {
        out_path = Str(rel_path);
    }
}

} // namespace

Vec3 DecodeRgbm(u8 r, u8 g, u8 b, u8 m, f32 max_range) noexcept {
    const f32 safe_range = (std::isfinite(max_range) && max_range > kMinRgbmRange) ? max_range : kDefaultRgbmMaxRange;
    const f32 mult = static_cast<f32>(m) * kInvByte * safe_range;
    return Vec3{static_cast<f32>(r), static_cast<f32>(g), static_cast<f32>(b)} * (kInvByte * mult);
}

std::array<u8, kRgbmChannelCount> EncodeRgbm(Vec3 hdr_rgb, f32 max_range) noexcept {
    const f32 safe_range = (std::isfinite(max_range) && max_range > kMinRgbmRange) ? max_range : kDefaultRgbmMaxRange;
    const Vec3 clean = DecodeHdrLinear(hdr_rgb, 1.0f) / safe_range;
    const f32 m_raw = std::clamp(std::max({clean.x, clean.y, clean.z, kMinMultiplier}), 0.0f, 1.0f);
    const f32 m_quant = std::ceil(m_raw * kByteScale) * kInvByte;
    if (m_quant <= 0.0f) return {0u, 0u, 0u, 0u};
    const f32 inv_m = 1.0f / m_quant;
    const auto to_u8 = [](f32 v) noexcept {
        return static_cast<u8>(std::clamp(std::lround(std::clamp(v, 0.0f, 1.0f) * kByteScale), 0L, kMaxByteLong));
    };
    return {to_u8(clean.x * inv_m), to_u8(clean.y * inv_m), to_u8(clean.z * inv_m), to_u8(m_quant)};
}

Vec3 DecodeHdrLinear(Vec3 raw_rgb, f32 exposure_scale) noexcept {
    const f32 scale = (std::isfinite(exposure_scale) && exposure_scale > 0.0f) ? exposure_scale : 0.0f;
    return Vec3{
        std::isfinite(raw_rgb.x) ? std::max(0.0f, raw_rgb.x * scale) : 0.0f,
        std::isfinite(raw_rgb.y) ? std::max(0.0f, raw_rgb.y * scale) : 0.0f,
        std::isfinite(raw_rgb.z) ? std::max(0.0f, raw_rgb.z * scale) : 0.0f,
    };
}

LightmapResolvedPaths ResolveLightmapPaths(const io::Vfs& vfs, StrView base_path, StrView dev_override_dir) {
    LightmapResolvedPaths out{};
    const auto normalized = io::NormalizePath(base_path);
    StrView dir;
    StrView stem;
    if (!normalized.has_value() || !SplitDirAndStem(*normalized, dir, stem)) return out;

    const Str prefix = Str(dir) + Str(stem);
    ResolveOneSidecar(vfs, dev_override_dir, prefix + Str(kDiffuseLmSuffix), out.diffuse_path, out.diffuse_from_dev);
    ResolveOneSidecar(vfs, dev_override_dir, prefix + Str(kDirectionalLmSuffix), out.directional_path,
                      out.directional_from_dev);
    return out;
}

Opt<LightmapSet> LightmapSet::FromRgbmBuffers(LightmapDesc desc, const std::vector<u8>& diffuse_rgba8,
                                              const std::vector<u8>& directional_rgba8) {
    usize pixels = 0u;
    if (!ValidatePixelCount(desc.width, desc.height, pixels) || diffuse_rgba8.size() != pixels * kRgbmChannelCount)
        return std::nullopt;
    std::vector<Vec3> hdr(pixels);
    for (usize i = 0u; i < pixels; ++i) {
        const usize base = i * kRgbmChannelCount;
        hdr[i] = DecodeRgbm(diffuse_rgba8[base], diffuse_rgba8[base + 1u], diffuse_rgba8[base + 2u],
                            diffuse_rgba8[base + kChannelA], desc.rgbm_max_range);
    }
    desc.is_hdr = false;
    return FromHdrBuffers(std::move(desc), std::move(hdr), directional_rgba8);
}

Opt<LightmapSet> LightmapSet::FromHdrBuffers(LightmapDesc desc, std::vector<Vec3> diffuse_hdr,
                                             const std::vector<u8>& directional_rgba8) {
    usize pixels = 0u;
    if (!ValidatePixelCount(desc.width, desc.height, pixels) || diffuse_hdr.size() != pixels) return std::nullopt;
    LightmapSet set{};
    set.m_desc = std::move(desc);
    set.m_hdr_pixels = std::move(diffuse_hdr);
    for (Vec3& p : set.m_hdr_pixels) p = DecodeHdrLinear(p, 1.0f);
    set.m_desc.has_directional = (directional_rgba8.size() == pixels * kRgbmChannelCount);
    if (set.m_desc.has_directional) set.m_dir_rgba8 = directional_rgba8;
    set.SetIntensityScale(set.m_desc.intensity_scale);
    return set;
}

Opt<LightmapSet> LightmapSet::Load(const io::Vfs& vfs, StrView base_path, StrView dev_override_dir, f32 rgbm_max_range,
                                   usize max_bytes) {
    const auto resolved = ResolveLightmapPaths(vfs, base_path, dev_override_dir);
    if (!resolved.diffuse_path.has_value()) return std::nullopt;
    const auto diff_bytes = LoadSidecarBytes(vfs, *resolved.diffuse_path, resolved.diffuse_from_dev, max_bytes);
    if (!diff_bytes.has_value()) return std::nullopt;

    u32 w = 0u;
    u32 h = 0u;
    const auto diff_rgba =
        DecodePngRgba8({reinterpret_cast<const core::byte*>(diff_bytes->data()), diff_bytes->size()}, w, h);
    if (!diff_rgba.has_value()) return std::nullopt;

    std::vector<u8> dir_rgba;
    Str dir_path;
    if (resolved.directional_path.has_value()) {
        if (const auto db = LoadSidecarBytes(vfs, *resolved.directional_path, resolved.directional_from_dev, max_bytes);
            db.has_value()) {
            u32 dw = 0u;
            u32 dh = 0u;
            if (const auto dec = DecodePngRgba8({reinterpret_cast<const core::byte*>(db->data()), db->size()}, dw, dh);
                dec.has_value() && dw == w && dh == h) {
                dir_rgba = *dec;
                dir_path = *resolved.directional_path;
            }
        }
    }

    LightmapDesc desc{Str(base_path),    w,    h, Vec2{1.0f, 1.0f}, Vec2{0.0f, 0.0f}, rgbm_max_range, 1.0f,
                      !dir_rgba.empty(), false};
    auto set = FromRgbmBuffers(std::move(desc), *diff_rgba, dir_rgba);
    if (!set.has_value()) return std::nullopt;
    set->m_diffuse_path = *resolved.diffuse_path;
    set->m_directional_path = std::move(dir_path);
    return set;
}

Vec2 LightmapSet::TransformUv(Vec2 uv) const noexcept {
    const f32 u = std::isfinite(uv.x) ? (uv.x * m_desc.uv_scale.x + m_desc.uv_offset.x) : 0.0f;
    const f32 v = std::isfinite(uv.y) ? (uv.y * m_desc.uv_scale.y + m_desc.uv_offset.y) : 0.0f;
    return Vec2{std::clamp(u, 0.0f, 1.0f), std::clamp(v, 0.0f, 1.0f)};
}

Vec3 LightmapSet::SampleHdrTexel(u32 x, u32 y) const noexcept {
    return m_hdr_pixels[static_cast<usize>(std::min(y, m_desc.height - 1u)) * m_desc.width +
                        std::min(x, m_desc.width - 1u)];
}

Vec3 LightmapSet::SampleDiffuse(Vec2 uv) const noexcept {
    if (!IsValid()) return Vec3{0.0f};
    const Vec2 t = TransformUv(uv);
    const f32 fx = t.x * static_cast<f32>(m_desc.width - 1u);
    const f32 fy = t.y * static_cast<f32>(m_desc.height - 1u);
    const auto x0 = static_cast<u32>(std::floor(fx));
    const auto y0 = static_cast<u32>(std::floor(fy));
    const u32 x1 = std::min(x0 + 1u, m_desc.width - 1u);
    const u32 y1 = std::min(y0 + 1u, m_desc.height - 1u);
    const f32 tx = fx - static_cast<f32>(x0);
    return math::Lerp(math::Lerp(SampleHdrTexel(x0, y0), SampleHdrTexel(x1, y0), tx),
                      math::Lerp(SampleHdrTexel(x0, y1), SampleHdrTexel(x1, y1), tx), fy - static_cast<f32>(y0));
}

Vec3 LightmapSet::SampleDirectionalFactor(Vec2 uv, Vec3 world_normal) const noexcept {
    if (!m_desc.has_directional || m_dir_rgba8.empty()) return Vec3{1.0f};
    const Vec2 t = TransformUv(uv);
    const auto x = static_cast<u32>(std::lround(t.x * static_cast<f32>(m_desc.width - 1u)));
    const auto y = static_cast<u32>(std::lround(t.y * static_cast<f32>(m_desc.height - 1u)));
    const usize b = (static_cast<usize>(y) * m_desc.width + x) * kRgbmChannelCount;
    const Vec3 enc{static_cast<f32>(m_dir_rgba8[b]) * kInvByte * 2.0f - 1.0f,
                   static_cast<f32>(m_dir_rgba8[b + 1u]) * kInvByte * 2.0f - 1.0f,
                   static_cast<f32>(m_dir_rgba8[b + 2u]) * kInvByte * 2.0f - 1.0f};
    const f32 half_lambert = math::Dot(math::SafeNormalize(world_normal, Vec3{0.0f, 1.0f, 0.0f}),
                                       math::SafeNormalize(enc, Vec3{0.0f, 1.0f, 0.0f})) *
                                 0.5f +
                             0.5f;
    const f32 mod = std::max(0.0f, half_lambert * kDirModulationScale + kDirModulationBias);
    return Vec3{math::Lerp(1.0f, mod, static_cast<f32>(m_dir_rgba8[b + kChannelA]) * kInvByte)};
}

Vec3 LightmapSet::SampleDirectional(Vec2 uv, Vec3 world_normal) const noexcept {
    return SampleDiffuse(uv) * SampleDirectionalFactor(uv, world_normal);
}

Vec3 LightmapSet::EvaluateBlendedIrradiance(Vec2 uv, Vec3 world_normal, Vec3 dynamic_sky_irradiance) const noexcept {
    const Vec3 sky = DecodeHdrLinear(dynamic_sky_irradiance, 1.0f);
    if (!IsValid()) return sky;
    return math::Lerp(sky, SampleDirectional(uv, world_normal) * m_desc.intensity_scale, m_blend_factor);
}

void LightmapSet::SetBlendFactor(f32 factor) noexcept {
    m_blend_factor = std::isfinite(factor) ? std::clamp(factor, 0.0f, 1.0f) : 0.0f;
}

void LightmapSet::SetIntensityScale(f32 scale) noexcept {
    m_desc.intensity_scale = (std::isfinite(scale) && scale > 0.0f) ? scale : 0.0f;
}

} // namespace client
