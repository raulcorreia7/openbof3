#pragma once

#include <engine/core/format_adapters.hpp>

namespace core::detail {

[[nodiscard]] bool HasPngSignature(ByteSpan raw) noexcept;

[[nodiscard]] Expected<AssetPayload, AssetError> DecodePng(ByteSpan raw);
[[nodiscard]] Expected<AssetPayload, AssetError> DecodeImagePayload(StrID fmt, ByteSpan raw,
                                                                    const ImageDecodeLimits& limits = {});
[[nodiscard]] Expected<DecodedKTX2Header, AssetError> DecodeKtx2Levels(ByteSpan raw);
[[nodiscard]] Expected<AssetPayload, AssetError> DecodeWebmContainer(ByteSpan raw);
[[nodiscard]] Expected<std::unique_ptr<core::IMovieSource>, AssetError>
OpenWebmImpl(std::shared_ptr<const io::ByteSource> source);

} // namespace core::detail
