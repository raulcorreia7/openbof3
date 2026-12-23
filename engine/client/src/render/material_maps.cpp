#include <engine/base/format_adapters.hpp>
#include <engine/base/io/path.hpp>
#include <engine/base/paths/utf8.hpp>
#include <engine/base/platform/files.hpp>
#include <engine/client/material_maps.hpp>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <limits>
#include <memory>

namespace client {

namespace {

namespace fs = std::filesystem;

constexpr f32 kInvByte = 1.0f / 255.0f;
constexpr f32 kMinRoughness = 0.04f;
constexpr f32 kMinGgxDenom = 1e-10f;
constexpr Vec3 kFlatNormal{0.0f, 0.0f, 1.0f};
constexpr std::array<StrView, 2> kNormalSuffixes{"_n.png", "_normal.png"};
constexpr std::array<StrView, 3> kEmissiveSuffixes{"_e.png", "_brightmap.png", "_emissive.png"};
constexpr std::array<StrView, 2> kOrmSuffixes{"_orm.png", "_metallic_roughness.png"};
constexpr std::array<StrView, 3> kRoughnessSuffixes{"_r.png", "_roughness.png", "_orm.png"};

[[nodiscard]] const core::FormatRegistry& ImageRegistry() {
    static const auto registry = [] {
        auto reg = std::make_unique<core::FormatRegistry>();
        core::RegisterStandardFormatAdapters(*reg);
        return reg;
    }();
    return *registry;
}

[[nodiscard]] bool SplitDirAndStem(StrView normalized, StrView& out_dir, StrView& out_stem) noexcept {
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

[[nodiscard]] Span<const StrView> SuffixesForKind(MaterialMapKind kind) noexcept {
    switch (kind) {
    case MaterialMapKind::Normal:
        return kNormalSuffixes;
    case MaterialMapKind::Emissive:
        return kEmissiveSuffixes;
    case MaterialMapKind::Orm:
        return kOrmSuffixes;
    case MaterialMapKind::Roughness:
        return kRoughnessSuffixes;
    }
    return kNormalSuffixes;
}

[[nodiscard]] Opt<MaterialMapImage> DecodePngBytes(MaterialMapKind kind, ByteSpan raw, Str resolved_path,
                                                   bool from_dev_override) {
    const auto payload = ImageRegistry().Decode(core::kFormatPng, raw);
    if (!payload.has_value() || payload->custom == nullptr) return std::nullopt;

    const auto decoded = std::static_pointer_cast<const core::DecodedImage>(payload->custom);
    if (decoded->width == 0u || decoded->height == 0u) return std::nullopt;
    const u64 pixels = static_cast<u64>(decoded->width) * decoded->height;
    if (pixels > static_cast<u64>(std::numeric_limits<usize>::max() / kMaterialRgbaChannels)) return std::nullopt;
    const auto expected = static_cast<usize>(pixels * kMaterialRgbaChannels);
    if (decoded->rgba8.size() != expected) return std::nullopt;

    MaterialMapImage out{};
    out.kind = kind;
    out.width = decoded->width;
    out.height = decoded->height;
    out.rgba.resize(expected);
    std::memcpy(out.rgba.data(), decoded->rgba8.data(), expected);
    out.resolved_path = std::move(resolved_path);
    out.is_fallback = false;
    out.from_dev_override = from_dev_override;
    return out;
}

[[nodiscard]] MaterialMapImage MakeFallbackImage(MaterialMapKind kind) {
    const auto px = NeutralFallbackRgba(kind);
    MaterialMapImage out{};
    out.kind = kind;
    out.width = 1u;
    out.height = 1u;
    out.rgba.assign(px.begin(), px.end());
    out.is_fallback = true;
    out.from_dev_override = false;
    return out;
}

} // namespace

std::array<u8, kMaterialRgbaChannels> NeutralFallbackRgba(MaterialMapKind kind) noexcept {
    switch (kind) {
    case MaterialMapKind::Normal:
        return {kNeutralNormalXYByte, kNeutralNormalXYByte, kNeutralNormalZByte, kOpaqueAlphaByte};
    case MaterialMapKind::Emissive:
        return {0u, 0u, 0u, kOpaqueAlphaByte};
    case MaterialMapKind::Orm:
        return {kNeutralOrmAoByte, kNeutralOrmRoughnessByte, kNeutralOrmMetallicByte, kOpaqueAlphaByte};
    case MaterialMapKind::Roughness:
        return {kNeutralOrmRoughnessByte, kNeutralOrmRoughnessByte, kNeutralOrmRoughnessByte, kOpaqueAlphaByte};
    }
    return {0u, 0u, 0u, kOpaqueAlphaByte};
}

Vec3 DecodeTangentNormal(u8 r, u8 g, u8 b) noexcept {
    const Vec3 raw{
        static_cast<f32>(r) * kInvByte * 2.0f - 1.0f,
        static_cast<f32>(g) * kInvByte * 2.0f - 1.0f,
        static_cast<f32>(b) * kInvByte * 2.0f - 1.0f,
    };
    return math::SafeNormalize(raw, kFlatNormal);
}

Vec3 DecodeOrm(u8 r, u8 g, u8 b) noexcept {
    return Vec3{
        std::clamp(static_cast<f32>(r) * kInvByte, 0.0f, 1.0f),
        std::clamp(static_cast<f32>(g) * kInvByte, kMinRoughness, 1.0f),
        std::clamp(static_cast<f32>(b) * kInvByte, 0.0f, 1.0f),
    };
}

f32 DecodeRoughness(u8 r) noexcept {
    return std::clamp(static_cast<f32>(r) * kInvByte, kMinRoughness, 1.0f);
}

f32 EvaluateGgxNdf(f32 ndh, f32 roughness) noexcept {
    const f32 safe_ndh = std::clamp(std::isfinite(ndh) ? ndh : 0.0f, 0.0f, 1.0f);
    const f32 safe_r = std::clamp(std::isfinite(roughness) ? roughness : kDefaultNeutralRoughness, kMinRoughness, 1.0f);
    const f32 a = safe_r * safe_r;
    const f32 a2 = a * a;
    const f32 denom = safe_ndh * safe_ndh * (a2 - 1.0f) + 1.0f;
    return a2 / std::max(math::kPi * denom * denom, kMinGgxDenom);
}

StrView MaterialMapKindName(MaterialMapKind kind) noexcept {
    switch (kind) {
    case MaterialMapKind::Normal:
        return "normal";
    case MaterialMapKind::Emissive:
        return "emissive";
    case MaterialMapKind::Orm:
        return "orm";
    case MaterialMapKind::Roughness:
        return "roughness";
    }
    return "normal";
}

MaterialMapSlot ResolveMaterialMap(const io::Vfs* vfs, StrView dev_root, StrView diffuse_path, MaterialMapKind kind) {
    MaterialMapSlot slot{};
    slot.kind = kind;
    slot.fallback_rgba = NeutralFallbackRgba(kind);

    const auto normalized = io::NormalizePath(diffuse_path);
    if (!normalized.has_value()) return slot;

    StrView dir;
    StrView stem;
    if (!SplitDirAndStem(*normalized, dir, stem)) return slot;

    const Span<const StrView> suffixes = SuffixesForKind(kind);
    Str candidate;
    for (const StrView suffix : suffixes) {
        candidate.assign(dir);
        candidate.append(stem);
        candidate.append(suffix);

        if (!dev_root.empty()) {
            const fs::path full = core::PathFromUtf8(dev_root) / candidate;
            std::error_code ec;
            if (fs::exists(full, ec) && !ec && fs::is_regular_file(full, ec) && !ec) {
                slot.path = core::PathToUtf8(full);
                slot.is_fallback = false;
                slot.from_dev_override = true;
                return slot;
            }
        }

        if (vfs != nullptr) {
            const auto info = vfs->Stat(candidate);
            if (info.has_value() && !info->directory) {
                slot.path = candidate;
                slot.is_fallback = false;
                slot.from_dev_override = false;
                return slot;
            }
        }
    }
    return slot;
}

MaterialMaps ResolveMaterialMaps(const io::Vfs* vfs, StrView dev_root, StrView diffuse_path) {
    MaterialMaps maps{};
    maps.diffuse_path = Str(diffuse_path);
    maps.normal = ResolveMaterialMap(vfs, dev_root, diffuse_path, MaterialMapKind::Normal);
    maps.emissive = ResolveMaterialMap(vfs, dev_root, diffuse_path, MaterialMapKind::Emissive);
    maps.orm = ResolveMaterialMap(vfs, dev_root, diffuse_path, MaterialMapKind::Orm);
    maps.roughness = ResolveMaterialMap(vfs, dev_root, diffuse_path, MaterialMapKind::Roughness);
    return maps;
}

MaterialMapImage LoadMaterialMapOrFallback(const io::Vfs* vfs, StrView dev_root, StrView diffuse_path,
                                           MaterialMapKind kind, usize max_bytes) {
    if (max_bytes == 0u) return MakeFallbackImage(kind);

    const MaterialMapSlot slot = ResolveMaterialMap(vfs, dev_root, diffuse_path, kind);
    if (slot.is_fallback) return MakeFallbackImage(kind);

    if (slot.from_dev_override) {
        try {
            const Str content = platform::ReadFile(core::PathFromUtf8(slot.path), max_bytes);
            const ByteSpan raw{reinterpret_cast<const core::byte*>(content.data()), content.size()};
            if (auto img = DecodePngBytes(kind, raw, slot.path, true); img.has_value()) {
                return std::move(*img);
            }
        } catch (const std::exception&) {
            return MakeFallbackImage(kind);
        }
        return MakeFallbackImage(kind);
    }

    if (vfs == nullptr) return MakeFallbackImage(kind);
    const auto file = vfs->Open(slot.path);
    if (!file.has_value() || *file == nullptr) return MakeFallbackImage(kind);

    const u64 file_size = (*file)->size();
    if (file_size == 0u || file_size > static_cast<u64>(max_bytes)) return MakeFallbackImage(kind);

    std::vector<core::byte> raw(static_cast<usize>(file_size));
    if (!io::ReadExact(**file, 0u, raw).has_value()) return MakeFallbackImage(kind);

    if (auto img = DecodePngBytes(kind, raw, slot.path, false); img.has_value()) {
        return std::move(*img);
    }
    return MakeFallbackImage(kind);
}

} // namespace client
