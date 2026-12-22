#pragma once

#include <engine/base/format_adapters.hpp>

namespace core::detail {

inline constexpr u32 kMaxImageDimension = 16384u;
inline constexpr u64 kMaxImagePixels = u64{64} * 1024u * 1024u; // 64M pixels (256 MiB RGBA8 max)

[[nodiscard]] constexpr bool image_dimensions_allowed(u64 w, u64 h) noexcept {
    if (w == 0u || h == 0u || w > kMaxImageDimension || h > kMaxImageDimension) return false;
    return w <= (kMaxImagePixels / h);
}

[[nodiscard]] bool has_png_signature(ByteSpan raw) noexcept;

[[nodiscard]] Expected<AssetPayload, AssetError> decode_png(ByteSpan raw);
[[nodiscard]] Expected<AssetPayload, AssetError> decode_image_payload(StrID fmt, ByteSpan raw);
[[nodiscard]] Expected<AssetPayload, AssetError> decode_ktx2(ByteSpan raw);
[[nodiscard]] Expected<AssetPayload, AssetError> decode_gltf(ByteSpan raw);
[[nodiscard]] Expected<AssetPayload, AssetError> decode_webm_container(ByteSpan raw);
[[nodiscard]] Expected<AssetPayload, AssetError> decode_markdown(StrID format, ByteSpan raw,
                                                                 const MarkdownOptions& options = {});
[[nodiscard]] Expected<std::unique_ptr<media::IMovieSource>, AssetError> open_webm_impl(std::vector<byte> owned);

} // namespace core::detail
