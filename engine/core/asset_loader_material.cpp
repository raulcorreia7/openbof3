#include <engine/core/asset_store.hpp>
#include <engine/core/format_adapters.hpp>
#include <engine/core/toml/toml.hpp>

#include "asset_store_internal.hpp"

#include <array>
#include <utility>

namespace core {

namespace {

constexpr u32 kMsdfChannelCount = 3u;
constexpr u32 kMtsdfChannelCount = 4u;

[[nodiscard]] bool ReadMaterialTexSlot(const toml::Table& tbl, StrView key, Str& out_path) {
    const toml::Value* val = tbl.find(key);
    if (val == nullptr) return true;
    const auto str = val->AsString();
    if (!str) return false;
    if (str->empty()) return true;
    if (!IsSafeConfinedRelativeRef(*str)) return false;
    out_path = Str(*str);
    return true;
}

[[nodiscard]] bool ReadMaterialFactorSlot(const toml::Table& tbl, StrView key, f32& out_factor) {
    const toml::Value* val = tbl.find(key);
    if (val == nullptr || val->IsString()) return true;
    const auto f = detail::ReadFiniteFloat(tbl, key);
    if (!f || *f < 0.0f || *f > 1.0f) return false;
    out_factor = *f;
    return true;
}

[[nodiscard]] bool ReadMaterialTexOrFactor(const toml::Table& tbl, StrView key, Str& out_tex, f32& out_factor) {
    const toml::Value* val = tbl.find(key);
    if (val == nullptr) return true;
    return val->IsString() ? ReadMaterialTexSlot(tbl, key, out_tex) : ReadMaterialFactorSlot(tbl, key, out_factor);
}

[[nodiscard]] bool ParseFontKindField(const toml::Table& root, FontAtlasMeta& meta) noexcept {
    const auto kind_str = root.GetString("kind").has_value() ? root.GetString("kind") : root.GetString("format");
    if (!kind_str) return false;
    if (EqualsIgnoreCaseAscii(*kind_str, "r8unorm") || EqualsIgnoreCaseAscii(*kind_str, "r8_coverage") ||
        EqualsIgnoreCaseAscii(*kind_str, "scalar")) {
        meta.kind = FontAtlasKind::ScalarCoverageR8;
        meta.channels = 1u;
        meta.linear_color = true;
        return true;
    }
    if (EqualsIgnoreCaseAscii(*kind_str, "msdf") || EqualsIgnoreCaseAscii(*kind_str, "msdf_rgb_linear")) {
        meta.kind = FontAtlasKind::MsdfRgbLinear;
        meta.channels = kMsdfChannelCount;
        meta.linear_color = true;
        return true;
    }
    return false;
}

[[nodiscard]] bool ParseFontChannelsAndDims(const toml::Table& root, FontAtlasMeta& meta) noexcept {
    if (const auto srgb = root.GetBool("srgb"); srgb && *srgb && meta.kind == FontAtlasKind::MsdfRgbLinear) {
        return false;
    }
    if (const auto ch = root.GetI64("channels")) {
        const bool ok_r8 = meta.kind == FontAtlasKind::ScalarCoverageR8 && *ch == 1;
        const bool ok_msdf = meta.kind == FontAtlasKind::MsdfRgbLinear &&
                             (std::cmp_equal(*ch, kMsdfChannelCount) || std::cmp_equal(*ch, kMtsdfChannelCount));
        if (!ok_r8 && !ok_msdf) return false;
        meta.channels = static_cast<u32>(*ch);
    }
    const auto w = root.GetI64("width");
    const auto h = root.GetI64("height");
    if (w || h) {
        if (!w || !h || *w <= 0 || *h <= 0 || !ImageDimensionsAllowed(static_cast<u64>(*w), static_cast<u64>(*h))) {
            return false;
        }
        meta.atlas_width = static_cast<u32>(*w);
        meta.atlas_height = static_cast<u32>(*h);
    }
    return true;
}

} // namespace

Expected<MaterialAsset, SemanticError> ParseMaterialToml(StrView toml_text) {
    auto parsed = toml::ParseText(toml_text);
    if (!parsed) return std::unexpected(SemanticError::ParseFailed);
    const toml::Table& root = parsed->GetTable("material") != nullptr ? *parsed->GetTable("material") : *parsed;

    MaterialAsset mat{};
    mat.from_manifest = true;
    constexpr std::array kSlots{
        std::pair{"albedo", &MaterialAsset::albedo}, std::pair{"normal", &MaterialAsset::normal},
        std::pair{"orm", &MaterialAsset::orm},       std::pair{"emissive", &MaterialAsset::emissive},
        std::pair{"height", &MaterialAsset::height}, std::pair{"palette_lut", &MaterialAsset::palette_lut},
    };
    for (const auto& [key, member] : kSlots) {
        if (!ReadMaterialTexSlot(root, key, mat.*member)) return std::unexpected(SemanticError::ValidationFailed);
    }
    if (!ReadMaterialTexSlot(root, "brightmap", mat.brightmap) ||
        !ReadMaterialTexOrFactor(root, "roughness", mat.roughness, mat.roughness_factor) ||
        !ReadMaterialTexOrFactor(root, "metallic", mat.metallic, mat.metallic_factor) ||
        !ReadMaterialFactorSlot(root, "roughness_factor", mat.roughness_factor) ||
        !ReadMaterialFactorSlot(root, "metallic_factor", mat.metallic_factor) ||
        !ReadMaterialFactorSlot(root, "alpha_cutoff", mat.alpha_cutoff)) {
        return std::unexpected(SemanticError::ValidationFailed);
    }
    if (const auto* mode_val = root.find("alpha_mode"); mode_val != nullptr) {
        const auto mode = mode_val->AsString();
        if (!mode) return std::unexpected(SemanticError::ValidationFailed);
        if (EqualsIgnoreCaseAscii(*mode, "opaque")) {
            mat.alpha_mode = MaterialAlphaMode::Opaque;
        } else if (EqualsIgnoreCaseAscii(*mode, "mask")) {
            mat.alpha_mode = MaterialAlphaMode::Mask;
        } else if (EqualsIgnoreCaseAscii(*mode, "blend")) {
            mat.alpha_mode = MaterialAlphaMode::Blend;
        } else {
            return std::unexpected(SemanticError::ValidationFailed);
        }
    }
    return mat;
}

Expected<MaterialAsset, SemanticError> LoadSemanticMaterial(const SemanticVfs& vfs, StrView logical_id) {
    auto res = vfs.Resolve(SemanticNamespace::Materials, logical_id);
    if (!res) {
        if (res.error() == SemanticError::NotFound) return MaterialAsset{};
        return std::unexpected(res.error());
    }
    auto bytes = vfs.ReadPrimary(*res);
    if (!bytes) return std::unexpected(bytes.error());
    const StrView text{reinterpret_cast<const char*>(bytes->data()), bytes->size()};
    return ParseMaterialToml(text);
}

Expected<FontAtlasMeta, SemanticError> ParseFontAtlasMetaToml(StrView toml_text) {
    auto parsed = toml::ParseText(toml_text);
    if (!parsed) return std::unexpected(SemanticError::ParseFailed);
    const toml::Table& root = parsed->GetTable("font") != nullptr ? *parsed->GetTable("font") : *parsed;

    FontAtlasMeta meta{};
    if (!ParseFontKindField(root, meta) || !ParseFontChannelsAndDims(root, meta)) {
        return std::unexpected(SemanticError::ValidationFailed);
    }
    if (const auto atlas = root.GetString("atlas"); atlas && !atlas->empty()) {
        if (!IsSafeConfinedRelativeRef(*atlas)) return std::unexpected(SemanticError::ValidationFailed);
        meta.atlas_path = Str(*atlas);
    }
    if (const auto px = detail::ReadFiniteFloat(root, "px_range")) meta.px_range = *px;
    if (meta.kind == FontAtlasKind::MsdfRgbLinear && meta.px_range <= 0.0f) {
        return std::unexpected(SemanticError::ValidationFailed);
    }
    if (const auto em = detail::ReadFiniteFloat(root, "em_size"); em && *em > 0.0f) meta.em_size = *em;
    return meta;
}

Expected<FontAtlasMeta, SemanticError> LoadSemanticFontMeta(const SemanticVfs& vfs, StrView logical_id) {
    auto res = vfs.Resolve(SemanticNamespace::Fonts, logical_id);
    if (!res) return std::unexpected(res.error());
    auto bytes = vfs.ReadPrimary(*res);
    if (!bytes) return std::unexpected(bytes.error());
    const StrView text{reinterpret_cast<const char*>(bytes->data()), bytes->size()};
    auto meta = ParseFontAtlasMetaToml(text);
    if (!meta) return std::unexpected(meta.error());
    if (!meta->atlas_path.empty()) {
        auto atlas = vfs.ReadConfinedSibling(*res, meta->atlas_path, detail::kMaxFontAssetBytes);
        if (!atlas) return std::unexpected(atlas.error());
    }
    return meta;
}

} // namespace core
