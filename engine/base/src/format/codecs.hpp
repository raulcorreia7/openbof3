#pragma once

#include <engine/base/format_adapters.hpp>

namespace core::detail {

[[nodiscard]] bool has_png_signature(ByteSpan raw) noexcept;

[[nodiscard]] Expected<AssetPayload, AssetError> decode_png(ByteSpan raw);
[[nodiscard]] Expected<AssetPayload, AssetError> decode_image_payload(StrID fmt, ByteSpan raw,
                                                                      const ImageDecodeLimits& limits = {});
[[nodiscard]] Expected<AssetPayload, AssetError> decode_ktx2(ByteSpan raw);
[[nodiscard]] Expected<AssetPayload, AssetError> decode_gltf(ByteSpan raw);
[[nodiscard]] Expected<AssetPayload, AssetError> decode_webm_container(ByteSpan raw);
[[nodiscard]] Expected<AssetPayload, AssetError> decode_markdown(StrID format, ByteSpan raw,
                                                                 const MarkdownOptions& options = {});
[[nodiscard]] Expected<std::unique_ptr<media::IMovieSource>, AssetError> open_webm_impl(std::vector<byte> owned);

} // namespace core::detail
