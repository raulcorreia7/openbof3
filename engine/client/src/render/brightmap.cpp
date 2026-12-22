#include <engine/base/format_adapters.hpp>
#include <engine/base/io/path.hpp>
#include <engine/client/brightmap.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <limits>
#include <memory>

namespace client {

namespace {

constexpr std::array<StrView, 3> kBrightmapSuffixes{"_e.png", "_brightmap.png", "_emissive.png"};
constexpr f32 kLumaR = 0.2126f;
constexpr f32 kLumaG = 0.7152f;
constexpr f32 kLumaB = 0.0722f;
constexpr f32 kInvByte = 1.0f / 255.0f;

[[nodiscard]] const core::FormatAdapterRegistry& image_registry() {
    static const auto registry = [] {
        auto reg = std::make_unique<core::FormatAdapterRegistry>();
        core::register_standard_format_adapters(*reg);
        return reg;
    }();
    return *registry;
}

[[nodiscard]] bool split_dir_and_stem(StrView normalized, StrView& out_dir, StrView& out_stem) noexcept {
    const usize slash = normalized.rfind('/');
    StrView filename = normalized;
    if (slash != StrView::npos) {
        out_dir = normalized.substr(0u, slash + 1u);
        filename = normalized.substr(slash + 1u);
    } else {
        out_dir = {};
    }
    const usize dot = filename.rfind('.');
    if (dot != StrView::npos && dot > 0u) {
        out_stem = filename.substr(0u, dot);
    } else {
        out_stem = filename;
    }
    return !out_stem.empty();
}

} // namespace

Opt<Str> resolve_brightmap_path(const io::vfs& vfs, StrView diffuse_path) {
    const auto normalized = io::normalize_path(diffuse_path);
    if (!normalized.has_value()) return std::nullopt;

    StrView dir;
    StrView stem;
    if (!split_dir_and_stem(*normalized, dir, stem)) return std::nullopt;

    Str candidate;
    candidate.reserve(dir.size() + stem.size() + kBrightmapSuffixes[1].size());
    for (const StrView suffix : kBrightmapSuffixes) {
        candidate.assign(dir);
        candidate.append(stem);
        candidate.append(suffix);
        const auto info = vfs.stat(candidate);
        if (info.has_value() && !info->directory) {
            return candidate;
        }
    }
    return std::nullopt;
}

Opt<BrightmapImage> load_companion_brightmap(const io::vfs& vfs, StrView diffuse_path, usize max_bytes) {
    if (max_bytes == 0u) return std::nullopt;

    const auto resolved = resolve_brightmap_path(vfs, diffuse_path);
    if (!resolved.has_value()) return std::nullopt;

    const auto file = vfs.open(*resolved);
    if (!file.has_value() || *file == nullptr) return std::nullopt;

    const u64 file_size = (*file)->size();
    if (file_size == 0u || file_size > static_cast<u64>(max_bytes)) return std::nullopt;

    std::vector<byte> raw(static_cast<usize>(file_size));
    if (!io::read_exact(**file, 0u, raw).has_value()) return std::nullopt;

    const auto payload = image_registry().decode(core::kFormatPng, ByteSpan{raw});
    if (!payload.has_value() || payload->custom == nullptr) return std::nullopt;

    const auto decoded = std::static_pointer_cast<const core::DecodedImage>(payload->custom);
    if (decoded->width == 0u || decoded->height == 0u) return std::nullopt;
    const u64 pixels = static_cast<u64>(decoded->width) * decoded->height;
    if (pixels > static_cast<u64>(std::numeric_limits<usize>::max() / 4u)) return std::nullopt;
    const auto expected_bytes = static_cast<usize>(pixels * 4u);
    if (decoded->rgba8.size() != expected_bytes) return std::nullopt;

    BrightmapImage out{};
    out.width = decoded->width;
    out.height = decoded->height;
    out.rgba.resize(expected_bytes);
    std::memcpy(out.rgba.data(), decoded->rgba8.data(), expected_bytes);
    out.resolved_path = *resolved;
    return out;
}

Vec3 extract_emissive_tint(const BrightmapImage& img) noexcept {
    if (img.width == 0u || img.height == 0u) return Vec3{0.0f};
    const u64 pixels = static_cast<u64>(img.width) * img.height;
    if (pixels > static_cast<u64>(std::numeric_limits<usize>::max() / 4u)) return Vec3{0.0f};
    const auto expected_bytes = static_cast<usize>(pixels * 4u);
    if (img.rgba.size() < expected_bytes) return Vec3{0.0f};

    f64 sum_r = 0.0;
    f64 sum_g = 0.0;
    f64 sum_b = 0.0;
    f64 sum_w = 0.0;
    for (usize i = 0u; i < expected_bytes; i += 4u) {
        const f32 r = static_cast<f32>(img.rgba[i + 0u]) * kInvByte;
        const f32 g = static_cast<f32>(img.rgba[i + 1u]) * kInvByte;
        const f32 b = static_cast<f32>(img.rgba[i + 2u]) * kInvByte;
        const f32 a = static_cast<f32>(img.rgba[i + 3u]) * kInvByte;
        const f32 luma = kLumaR * r + kLumaG * g + kLumaB * b;
        const f64 weight = static_cast<f64>(a * luma);
        if (weight > 0.0) {
            sum_r += static_cast<f64>(r) * weight;
            sum_g += static_cast<f64>(g) * weight;
            sum_b += static_cast<f64>(b) * weight;
            sum_w += weight;
        }
    }
    if (sum_w <= 0.0) return Vec3{0.0f};
    const f64 inv_w = 1.0 / sum_w;
    return Vec3{
        std::clamp(static_cast<f32>(sum_r * inv_w), 0.0f, 1.0f),
        std::clamp(static_cast<f32>(sum_g * inv_w), 0.0f, 1.0f),
        std::clamp(static_cast<f32>(sum_b * inv_w), 0.0f, 1.0f),
    };
}

void apply_brightmap_emissive(Vec3& emissive_color, f32& emissive_intensity, const BrightmapImage& img,
                              f32 intensity_scale) noexcept {
    const Vec3 tint = extract_emissive_tint(img);
    const f32 luma = kLumaR * tint.x + kLumaG * tint.y + kLumaB * tint.z;
    const f32 safe_scale = (std::isfinite(intensity_scale) && intensity_scale > 0.0f) ? intensity_scale : 0.0f;
    emissive_color = tint;
    emissive_intensity = luma * safe_scale;
}

} // namespace client
