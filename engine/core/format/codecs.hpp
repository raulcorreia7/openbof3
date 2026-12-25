#pragma once

#include <engine/core/format_adapters.hpp>

namespace core::detail {

[[nodiscard]] bool HasPngSignature(ByteSpan raw) noexcept;

[[nodiscard]] Expected<AssetPayload, AssetError> DecodePng(ByteSpan raw);
[[nodiscard]] Expected<AssetPayload, AssetError> DecodeImagePayload(StrID fmt, ByteSpan raw,
                                                                    const ImageDecodeLimits& limits = {});
[[nodiscard]] Expected<AssetPayload, AssetError> DecodeKtx2(ByteSpan raw);
[[nodiscard]] Expected<AssetPayload, AssetError> DecodeGltf(ByteSpan raw);
[[nodiscard]] Expected<AssetPayload, AssetError> DecodeWebmContainer(ByteSpan raw);
[[nodiscard]] Expected<AssetPayload, AssetError> DecodeMarkdown(StrID format, ByteSpan raw,
                                                                const MarkdownOptions& options = {});
[[nodiscard]] Expected<std::unique_ptr<core::IMovieSource>, AssetError> OpenWebmImpl(std::vector<byte> owned);

} // namespace core::detail
