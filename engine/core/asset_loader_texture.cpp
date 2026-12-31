#include <engine/core/asset_store.hpp>
#include <engine/core/checked.hpp>
#include <engine/core/format_adapters.hpp>
#include <engine/core/toml/toml.hpp>

#include "asset_store_internal.hpp"
#include "format/codecs.hpp"

#include <algorithm>
#include <cmath>
#include <utility>

namespace core {} // namespace core

namespace core::detail {

Expected<DecodedTextureAsset, SemanticError> DecodeTextureBytes(ByteSpan bytes, StrView path, StrView pack_id,
                                                                StrView extension) {
    DecodedTextureAsset out{};
    out.path = Str(path);
    out.pack_id = Str(pack_id);
    if (EqualsIgnoreCaseAscii(extension, ".ktx2") || EndsWithIgnoreCaseAscii(path, ".ktx2")) {
        auto ktx = DecodeKtx2(bytes);
        if (!ktx || !ktx->custom) return std::unexpected(SemanticError::ParseFailed);
        const auto hdr = std::static_pointer_cast<const DecodedKTX2Header>(ktx->custom);
        out.width = hdr->pixel_width;
        out.height = hdr->pixel_height;
        out.channels = kRgbaChannels;
        out.mip_count = std::max(1u, hdr->level_count);
        out.vk_format = hdr->vk_format;
        out.from_ktx2 = true;
        out.rgba8 = hdr->rgba8_level0;
        out.additional_mips = hdr->additional_mips;
        return out;
    }

    auto img = DecodeImage(bytes);
    if (!img) return std::unexpected(SemanticError::ParseFailed);
    out.width = img->width;
    out.height = img->height;
    out.channels = img->channels;
    out.mip_count = 1u;
    out.from_ktx2 = false;
    out.rgba8 = std::move(img->rgba8);
    return out;
}

} // namespace core::detail

namespace core {

namespace {

[[nodiscard]] Str StripExtensionStem(StrView path, StrView ext) {
    if (!ext.empty() && detail::EndsWithIgnoreCaseAscii(path, ext)) {
        return Str(path.substr(0u, path.size() - ext.size()));
    }
    const usize dot = path.rfind('.');
    const usize slash = path.rfind('/');
    if (dot != StrView::npos && (slash == StrView::npos || dot > slash)) {
        return Str(path.substr(0u, dot));
    }
    return Str(path);
}

[[nodiscard]] bool ReadSpritePivotAxis(const toml::Table& tbl, StrView px_key, StrView norm_key, u32 axis_extent,
                                       f32& out_pivot) noexcept {
    if (const auto px = detail::ReadFiniteFloat(tbl, px_key)) {
        out_pivot = *px / static_cast<f32>(axis_extent);
    } else if (tbl.find(norm_key) != nullptr) {
        const auto norm = detail::ReadFiniteFloat(tbl, norm_key);
        if (!norm) return false;
        out_pivot = *norm;
    }
    return std::isfinite(out_pivot) && out_pivot >= 0.0f && out_pivot <= 1.0f;
}

[[nodiscard]] bool ReadSpriteRectField(const toml::Table& tbl, StrView primary, StrView alias, bool positive_only,
                                       u32& out_value) noexcept {
    const auto raw = tbl.GetI64(primary).has_value() ? tbl.GetI64(primary) : tbl.GetI64(alias);
    if (!raw) return false;
    if (positive_only ? (*raw <= 0) : (*raw < 0)) return false;
    const auto cast = CheckedCast<u32>(*raw);
    if (!cast) return false;
    out_value = *cast;
    return true;
}

[[nodiscard]] Expected<SpriteFrameMeta, SemanticError> ParseOneSpriteFrame(const toml::Table& tbl, u32 albedo_w,
                                                                           u32 albedo_h) {
    u32 x = 0u;
    u32 y = 0u;
    u32 w = 0u;
    u32 h = 0u;
    if (!ReadSpriteRectField(tbl, "x", {}, false, x) || !ReadSpriteRectField(tbl, "y", {}, false, y) ||
        !ReadSpriteRectField(tbl, "w", "width", true, w) || !ReadSpriteRectField(tbl, "h", "height", true, h)) {
        return std::unexpected(SemanticError::ValidationFailed);
    }
    const auto x_end = CheckedAdd(x, w);
    const auto y_end = CheckedAdd(y, h);
    if (!x_end || !y_end || *x_end > albedo_w || *y_end > albedo_h) {
        return std::unexpected(SemanticError::ValidationFailed);
    }

    f32 pivot_x = detail::kDefaultPivot;
    f32 pivot_y = detail::kDefaultPivot;
    if (!ReadSpritePivotAxis(tbl, "pivot_px_x", "pivot_x", w, pivot_x) ||
        !ReadSpritePivotAxis(tbl, "pivot_px_y", "pivot_y", h, pivot_y)) {
        return std::unexpected(SemanticError::ValidationFailed);
    }

    const f32 inv_w = 1.0f / static_cast<f32>(albedo_w);
    const f32 inv_h = 1.0f / static_cast<f32>(albedo_h);
    return SpriteFrameMeta{
        .x = x,
        .y = y,
        .width = w,
        .height = h,
        .pivot_x = pivot_x,
        .pivot_y = pivot_y,
        .u0 = static_cast<f32>(x) * inv_w,
        .v0 = static_cast<f32>(y) * inv_h,
        .u1 = static_cast<f32>(*x_end) * inv_w,
        .v1 = static_cast<f32>(*y_end) * inv_h,
    };
}

} // namespace

Expected<DecodedTextureAsset, SemanticError> LoadSemanticTexture(const SemanticVfs& vfs, StrView logical_id) {
    auto res = vfs.Resolve(SemanticNamespace::Textures, logical_id);
    if (!res) return std::unexpected(res.error());
    auto bytes = vfs.ReadPrimary(*res);
    if (!bytes) return std::unexpected(bytes.error());
    return detail::DecodeTextureBytes(ByteSpan{*bytes}, res->path, res->pack_id, res->extension);
}

Expected<SpriteMeta, SemanticError> ParseSpriteMetaToml(StrView toml_text, u32 albedo_width, u32 albedo_height) {
    if (!ImageDimensionsAllowed(albedo_width, albedo_height)) {
        return std::unexpected(SemanticError::ValidationFailed);
    }
    auto parsed = toml::ParseText(toml_text);
    if (!parsed) return std::unexpected(SemanticError::ParseFailed);
    const toml::Table& root = parsed->GetTable("sprite") != nullptr ? *parsed->GetTable("sprite") : *parsed;

    SpriteMeta meta{};
    meta.albedo_width = albedo_width;
    meta.albedo_height = albedo_height;
    if (root.find("fps") != nullptr) {
        const auto fps = detail::ReadFiniteFloat(root, "fps");
        if (!fps || *fps <= 0.0f || *fps > SpriteMeta::kMaxFps) {
            return std::unexpected(SemanticError::ValidationFailed);
        }
        meta.fps = *fps;
    }
    if (root.find("brightmap") != nullptr) {
        const auto bm = root.GetString("brightmap");
        if (!bm || (!bm->empty() && !IsSafeConfinedRelativeRef(*bm))) {
            return std::unexpected(SemanticError::ValidationFailed);
        }
        meta.brightmap = Str(*bm);
    }

    const toml::Array* frames = root.GetArray("frames");
    if (frames == nullptr || frames->empty() || frames->size() > SpriteMeta::kMaxFrames) {
        return std::unexpected(SemanticError::ValidationFailed);
    }
    meta.frames.reserve(frames->size());
    for (const auto& elem : *frames) {
        const toml::Table* ft = elem.AsTable();
        if (ft == nullptr) return std::unexpected(SemanticError::ValidationFailed);
        auto frame = ParseOneSpriteFrame(*ft, albedo_width, albedo_height);
        if (!frame) return std::unexpected(frame.error());
        meta.frames.push_back(*frame);
    }
    return meta;
}

Expected<DecodedSpriteAsset, SemanticError> LoadSemanticSprite(const SemanticVfs& vfs, StrView logical_id) {
    auto res = vfs.Resolve(SemanticNamespace::Sprites, logical_id);
    if (!res) return std::unexpected(res.error());
    auto bytes = vfs.ReadPrimary(*res);
    if (!bytes) return std::unexpected(bytes.error());
    auto albedo = detail::DecodeTextureBytes(ByteSpan{*bytes}, res->path, res->pack_id, res->extension);
    if (!albedo) return std::unexpected(albedo.error());

    DecodedSpriteAsset out{};
    out.albedo = std::move(*albedo);

    const Str stem = StripExtensionStem(res->path, res->extension);
    const usize slash = stem.rfind('/');
    const Str meta_file = (slash == Str::npos ? stem : stem.substr(slash + 1u)) + ".meta.toml";
    auto meta_bytes = vfs.ReadConfinedSibling(*res, meta_file, detail::kMaxSpriteMetaBytes);
    if (!meta_bytes) {
        if (meta_bytes.error() != SemanticError::NotFound) return std::unexpected(meta_bytes.error());
        out.meta.albedo_width = out.albedo.width;
        out.meta.albedo_height = out.albedo.height;
        out.meta.frames.push_back(SpriteFrameMeta{0u, 0u, out.albedo.width, out.albedo.height, detail::kDefaultPivot,
                                                  detail::kDefaultPivot, 0.0f, 0.0f, 1.0f, 1.0f});
        return out;
    }

    const StrView meta_text{reinterpret_cast<const char*>(meta_bytes->data()), meta_bytes->size()};
    auto parsed_meta = ParseSpriteMetaToml(meta_text, out.albedo.width, out.albedo.height);
    if (!parsed_meta) return std::unexpected(parsed_meta.error());
    if (!parsed_meta->brightmap.empty()) {
        auto bm_bytes = vfs.ReadConfinedSibling(*res, parsed_meta->brightmap, detail::kMaxSpriteAssetBytes);
        if (!bm_bytes) return std::unexpected(bm_bytes.error());
        auto bm = detail::DecodeTextureBytes(ByteSpan{*bm_bytes}, parsed_meta->brightmap, res->pack_id, {});
        if (!bm || bm->width != out.albedo.width || bm->height != out.albedo.height) {
            return std::unexpected(SemanticError::ValidationFailed);
        }
        out.brightmap = std::move(*bm);
    }
    out.meta = std::move(*parsed_meta);
    return out;
}

} // namespace core
