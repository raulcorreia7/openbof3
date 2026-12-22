#include <engine/base/asset_store.hpp>
#include <engine/base/format_adapters.hpp>

#include "codecs.hpp"

namespace core::detail {

Expected<AssetPayload, AssetError> decode_webm_container(ByteSpan /*raw*/) {
    return std::unexpected(AssetError::DecodeFailed);
}

} // namespace core::detail

namespace media {

Expected<std::unique_ptr<IMovieSource>, AssetError> open_movie(ByteSpan /*bytes*/) {
    return std::unexpected(AssetError::DecodeFailed);
}

Expected<std::unique_ptr<IMovieSource>, AssetError> open_movie(std::vector<byte> /*owned_bytes*/) {
    return std::unexpected(AssetError::DecodeFailed);
}

} // namespace media
