#include <engine/core/asset_store.hpp>
#include <engine/core/format_adapters.hpp>

#include "../format/codecs.hpp"

namespace core::detail {

Expected<AssetPayload, AssetError> DecodeWebmContainer(ByteSpan /*raw*/) {
    return std::unexpected(AssetError::DecodeFailed);
}

} // namespace core::detail

namespace core {

Expected<std::unique_ptr<IMovieSource>, AssetError> OpenMovie(std::shared_ptr<const io::ByteSource> /*source*/) {
    return std::unexpected(AssetError::DecodeFailed);
}

Expected<std::unique_ptr<IMovieSource>, AssetError> OpenMovie(ByteSpan /*bytes*/) {
    return std::unexpected(AssetError::DecodeFailed);
}

Expected<std::unique_ptr<IMovieSource>, AssetError> OpenMovie(std::vector<byte> /*owned_bytes*/) {
    return std::unexpected(AssetError::DecodeFailed);
}

} // namespace core
