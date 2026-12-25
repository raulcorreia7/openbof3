#pragma once

// Unified namespace core::format exposing the format registry and standard media/data codecs.
// Zero `using namespace` directives; clean per-symbol aliases only.

#include <engine/core/asset_store.hpp>
#include <engine/core/format_adapters.hpp>
#include <engine/core/json/json.hpp>
#include <engine/core/toml/toml.hpp>
#include <engine/core/vfs/async_vfs.hpp>

namespace core::format {

using Registry = core::FormatRegistry;
using Payload = core::AssetPayload;
using DecodeFn = core::FormatDecodeFn;
using Error = core::AssetError;

inline void RegisterStandard(Registry& registry) {
    core::RegisterStandardFormatAdapters(registry);
}

inline void RegisterStandard(core::AssetSystem& store) {
    core::RegisterStandardFormatAdapters(store);
}

using core::EncodePNG;

} // namespace core::format

namespace core::format::image {

using core::AsyncTextureCacheStats;
using core::AsyncTextureDecoder;
using core::DecodedImage;
using core::DecodedKTX2Header;
using core::DecodedKTX2Level;
using core::ImageDecodeLimits;
using core::ImageDimensionsAllowed;
using core::kDefaultMaxImageDimension;
using core::kDefaultMaxImagePixels;
using core::kDefaultMaxImageWorkbufBytes;
using core::kRgbaChannels;

using core::DecodeImage;
using core::EncodePNG;

[[nodiscard]] inline core::Expected<DecodedImage, core::AssetError> Decode(core::ByteSpan raw,
                                                                           const ImageDecodeLimits& limits = {}) {
    return core::DecodeImage(raw, limits);
}

[[nodiscard]] inline core::cstr BackendName() noexcept {
    return core::ImageDecoderBackendName();
}

[[nodiscard]] inline core::cstr Ktx2BackendName() noexcept {
    return core::Ktx2DecoderBackendName();
}

} // namespace core::format::image

namespace core::format::gltf {

using core::DecodedGLTFTextures;
using core::DecodedModelSummary;
using core::GLTFMaterialTextures;
using core::GLTFRead;

[[nodiscard]] inline core::Expected<DecodedGLTFTextures, core::AssetError> DecodeTextures(core::ByteSpan raw,
                                                                                          const GLTFRead& read = {}) {
    return core::DecodeGltfTextures(raw, read);
}

[[nodiscard]] inline core::cstr BackendName() noexcept {
    return core::MeshDecoderBackendName();
}

} // namespace core::format::gltf

namespace core::format::video {

using core::IMovieSource;
using core::MovieCodec;

[[nodiscard]] inline core::Expected<std::unique_ptr<IMovieSource>, core::AssetError> OpenMovie(core::ByteSpan bytes) {
    return core::OpenMovie(bytes);
}

[[nodiscard]] inline core::Expected<std::unique_ptr<IMovieSource>, core::AssetError>
OpenMovie(std::vector<core::byte> owned_bytes) {
    return core::OpenMovie(std::move(owned_bytes));
}

[[nodiscard]] inline core::Expected<std::unique_ptr<IMovieSource>, core::AssetError>
OpenWebmAv1Movie(core::ByteSpan bytes) {
    return core::OpenWebmAv1Movie(bytes);
}

[[nodiscard]] inline core::Expected<std::unique_ptr<IMovieSource>, core::AssetError>
OpenWebmAv1Movie(std::vector<core::byte> owned_bytes) {
    return core::OpenWebmAv1Movie(std::move(owned_bytes));
}

} // namespace core::format::video

namespace core::format::json {

using core::json::AppendEscaped;
using core::json::Escape;
using core::json::kDefaultReserveBytes;
using core::json::kMaxParseDepth;
using core::json::ParseText;
using core::json::Value;
using core::json::Writer;

} // namespace core::format::json

namespace core::format::toml {

using core::toml::Array;
using core::toml::ParseText;
using core::toml::Serialize;
using core::toml::Table;
using core::toml::Value;

} // namespace core::format::toml

namespace core::format::csv {

using core::DecodedCSV;

} // namespace core::format::csv

namespace core::format::markdown {

using core::MarkdownDocument;
using core::MarkdownFlavor;
using core::MarkdownHeading;
using core::MarkdownLink;
using core::MarkdownOptions;

[[nodiscard]] inline core::Expected<MarkdownDocument, core::AssetError> Parse(core::ByteSpan utf8,
                                                                              const MarkdownOptions& options = {}) {
    return core::ParseMarkdown(utf8, options);
}

} // namespace core::format::markdown

namespace core::format::zstd {

using io::kDefaultZstdCompressionLevel;
using io::kDefaultZstdMaxOutputBytes;
using io::ZstdError;

[[nodiscard]] inline core::Expected<std::vector<core::byte>, ZstdError>
Compress(core::ByteSpan input, core::i32 level = kDefaultZstdCompressionLevel) {
    return io::ZstdCompress(input, level);
}

[[nodiscard]] inline core::Expected<std::vector<core::byte>, ZstdError>
Decompress(core::ByteSpan input, core::usize max_output_bytes = kDefaultZstdMaxOutputBytes) {
    return io::ZstdDecompress(input, max_output_bytes);
}

} // namespace core::format::zstd
