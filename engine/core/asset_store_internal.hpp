#pragma once

#include <engine/core/asset_store.hpp>
#include <engine/core/strings.hpp>
#include <engine/core/toml/toml.hpp>
#include <engine/core/vfs/mount.hpp>

#include <cmath>
#include <limits>

namespace core::detail {

inline constexpr usize kUnboundedAssetBytes = std::numeric_limits<usize>::max();
inline constexpr usize kMaxTextureAssetBytes = kUnboundedAssetBytes;
inline constexpr usize kMaxSpriteAssetBytes = kUnboundedAssetBytes;
inline constexpr usize kMaxModelAssetBytes = kUnboundedAssetBytes;
inline constexpr usize kMaxMaterialAssetBytes = kUnboundedAssetBytes;
inline constexpr usize kMaxShaderAssetBytes = kUnboundedAssetBytes;
inline constexpr usize kMaxAudioAssetBytes = kUnboundedAssetBytes;
inline constexpr usize kMaxFontAssetBytes = kUnboundedAssetBytes;
inline constexpr usize kMaxMovieAssetBytes = kUnboundedAssetBytes;
inline constexpr usize kMaxLocaleAssetBytes = kUnboundedAssetBytes;
inline constexpr usize kMaxOverlayAssetBytes = kUnboundedAssetBytes;
inline constexpr usize kMaxDataAssetBytes = kUnboundedAssetBytes;
inline constexpr usize kMaxSpriteMetaBytes = kUnboundedAssetBytes;
inline constexpr f32 kDefaultPivot = 0.5f;

[[nodiscard]] inline Str NormalizeMatchPath(StrView raw) {
    Str out;
    out.reserve(raw.size());
    for (const char ch : raw) {
        const char norm = (ch == '\\') ? '/' : ch;
        if (norm == '/' && !out.empty() && out.back() == '/') continue;
        out.push_back(norm);
    }
    while (!out.empty() && out.front() == '/') out.erase(out.begin());
    while (!out.empty() && out.back() == '/') out.pop_back();
    return out;
}

[[nodiscard]] inline bool EndsWithIgnoreCaseAscii(StrView value, StrView suffix) noexcept {
    if (value.size() < suffix.size()) return false;
    return EqualsIgnoreCaseAscii(value.substr(value.size() - suffix.size()), suffix);
}

[[nodiscard]] inline bool StartsWithIgnoreCaseAscii(StrView value, StrView prefix) noexcept {
    if (value.size() < prefix.size()) return false;
    return EqualsIgnoreCaseAscii(value.substr(0u, prefix.size()), prefix);
}

[[nodiscard]] inline Opt<f32> ReadFiniteFloat(const toml::Table& tbl, StrView key) noexcept {
    if (const auto f = tbl.GetF64(key); f && std::isfinite(*f)) {
        return static_cast<f32>(*f);
    }
    if (const auto i = tbl.GetI64(key)) {
        return static_cast<f32>(*i);
    }
    return std::nullopt;
}

[[nodiscard]] Expected<DecodedTextureAsset, SemanticError> DecodeTextureBytes(ByteSpan bytes, StrView path,
                                                                              StrView pack_id, StrView extension);

} // namespace core::detail
