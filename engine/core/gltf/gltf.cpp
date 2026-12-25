#include <engine/core/bytes.hpp>
#include <engine/core/format_adapters.hpp>
#include <engine/core/vfs/path.hpp>

#include "../format/codecs.hpp"
#include "gltf_uri.hpp"

#include <algorithm>
#include <cstring>
#include <memory>
#include <span>
#include <utility>
#include <vector>

#if defined(__GNUC__) || defined(__clang__)
  #pragma GCC diagnostic push
  #pragma GCC diagnostic ignored "-Wconversion"
  #pragma GCC diagnostic ignored "-Wsign-conversion"
  #pragma GCC diagnostic ignored "-Wunused-function"
  #pragma GCC diagnostic ignored "-Wmissing-field-initializers"
  #pragma GCC diagnostic ignored "-Wunused-parameter"
#endif

#ifndef __clang_analyzer__
  #define CGLTF_IMPLEMENTATION
#endif
#include <cgltf.h>

#if defined(__GNUC__) || defined(__clang__)
  #pragma GCC diagnostic pop
#endif

namespace core {

namespace {

Opt<Str> GltfPath(StrView uri) {
    Str path(uri);
    path.resize(cgltf_decode_uri(path.data()));
    if (path.find_first_of("%?#;\\") != Str::npos) return {};
    auto normalized = io::NormalizePath(path);
    if (!normalized) return {};
    return *normalized;
}

using GLTFDocument = std::unique_ptr<cgltf_data, decltype(&cgltf_free)>;

bool IsValidGltfUri(StrView uri) {
    if (!uri.starts_with("data:")) return GltfPath(uri).has_value();
    const auto parsed = detail::ParseGltfDataUri(uri);
    if (!parsed) return false;
    return parsed->base64 ? detail::IsValidBase64(parsed->payload) : detail::IsValidPercentEncoding(parsed->payload);
}

bool ValidateGltfBuffers(const cgltf_data& data) {
    for (const auto& buffer : std::span(data.buffers, data.buffers_count)) {
        if (!buffer.uri && (&buffer != data.buffers || !data.bin || buffer.size > data.bin_size)) return false;
        if (buffer.uri && !IsValidGltfUri(buffer.uri)) return false;
    }
    return true;
}

bool ValidateGltfImages(const cgltf_data& data) {
    return std::ranges::all_of(std::span(data.images, data.images_count), [](const auto& image) {
        return image.uri ? (!image.buffer_view && IsValidGltfUri(image.uri))
                         : (image.buffer_view != nullptr && image.mime_type != nullptr);
    });
}

bool ValidateGltfTextures(const cgltf_data& data) {
    return std::ranges::all_of(std::span(data.textures, data.textures_count), [](const auto& texture) {
        return (!texture.has_webp || texture.webp_image != nullptr) &&
               (!texture.has_basisu || texture.basisu_image != nullptr) &&
               (texture.image != nullptr || texture.webp_image != nullptr || texture.basisu_image != nullptr);
    });
}

bool ValidateGltfResources(const cgltf_data& data) {
    return ValidateGltfBuffers(data) && ValidateGltfImages(data) && ValidateGltfTextures(data);
}

GLTFDocument ParseGltf(ByteSpan raw) {
    if (raw.empty()) return {nullptr, cgltf_free};
    cgltf_options options{};
    cgltf_data* parsed = nullptr;
    const auto rc = cgltf_parse(&options, raw.data(), raw.size(), &parsed);
    GLTFDocument data(parsed, cgltf_free);
    if (rc != cgltf_result_success || !data || !data->asset.version || StrView(data->asset.version) != "2.0" ||
        cgltf_validate(data.get()) != cgltf_result_success)
        return {nullptr, cgltf_free};
    if (!ValidateGltfResources(*data)) return {nullptr, cgltf_free};
    return data;
}

Expected<std::vector<byte>, AssetError> ReadGltfUri(StrView uri, const GLTFRead& read) {
    if (!uri.starts_with("data:")) {
        auto path = GltfPath(uri);
        if (!path || !read) return std::unexpected(AssetError::VFSError);
        return read(*path);
    }

    const auto parsed = detail::ParseGltfDataUri(uri);
    if (!parsed) return std::unexpected(AssetError::DecodeFailed);
    auto bytes = parsed->base64 ? detail::DecodeBase64(parsed->payload) : detail::DecodePercentEncoded(parsed->payload);
    if (!bytes) return std::unexpected(AssetError::DecodeFailed);
    return std::move(*bytes);
}

Expected<ByteSpan, AssetError> ReadGltfImageBytes(const cgltf_data& data, const cgltf_image& image,
                                                  const GLTFRead& read, std::vector<byte>& owned) {
    if (image.uri) {
        auto contents = ReadGltfUri(image.uri, read);
        if (!contents) return std::unexpected(contents.error());
        owned = std::move(*contents);
        return ByteSpan{owned};
    }
    const auto& view = *image.buffer_view;
    const auto& buffer = *view.buffer;
    if (view.offset > buffer.size || view.size > buffer.size - view.offset || view.has_meshopt_compression)
        return std::unexpected(AssetError::DecodeFailed);
    ByteSpan bytes;
    if (buffer.uri) {
        auto contents = ReadGltfUri(buffer.uri, read);
        if (!contents) return std::unexpected(contents.error());
        owned = std::move(*contents);
        bytes = owned;
    } else {
        bytes = ByteSpan{static_cast<const byte*>(data.bin), data.bin_size};
    }
    if (bytes.size() < buffer.size) return std::unexpected(AssetError::DecodeFailed);
    return bytes.subspan(view.offset, view.size);
}

StrView ExpectedGltfImageMime(StrID format, ByteSpan bytes) noexcept {
    if (format == kFormatKtx2) return "image/ktx2";
    if (format == kFormatWebp) return "image/webp";
    if (detail::HasPngSignature(bytes)) return "image/png";
    return "image/jpeg";
}

bool ValidGltfImageSignature(StrID format, StrView mime, ByteSpan bytes) noexcept {
    constexpr usize kWebpHeaderSize = 12u;
    constexpr usize kWebpTagLen = 4u;
    constexpr usize kWebpFormatTagOffset = 8u;
    constexpr std::array<byte, 2> kJpegSoi{byte{0xFF}, byte{0xD8}};
    if (format == kFormatWebp) {
        return bytes.size() >= kWebpHeaderSize && std::memcmp(bytes.data(), "RIFF", kWebpTagLen) == 0 &&
               std::memcmp(bytes.data() + kWebpFormatTagOffset, "WEBP", kWebpTagLen) == 0;
    }
    if (mime == "image/jpeg") {
        return bytes.size() >= kJpegSoi.size() && bytes[0] == kJpegSoi[0] && bytes[1] == kJpegSoi[1];
    }
    return true;
}

Expected<AssetPayload, AssetError> DecodeGltfImage(const cgltf_data& data, const cgltf_image& image, StrID format,
                                                   const GLTFRead& read) {
    std::vector<byte> owned;
    const auto bytes = ReadGltfImageBytes(data, image, read, owned);
    if (!bytes) return std::unexpected(bytes.error());

    const StrView mime = ExpectedGltfImageMime(format, *bytes);
    if (image.mime_type && mime != StrView(image.mime_type)) return std::unexpected(AssetError::DecodeFailed);
    if (image.uri && StrView(image.uri).starts_with("data:")) {
        const auto data_uri = detail::ParseGltfDataUri(image.uri);
        if (!data_uri || data_uri->media_type != mime) return std::unexpected(AssetError::DecodeFailed);
    }
    if (format == kFormatKtx2) return detail::DecodeKtx2(*bytes);
    if (!ValidGltfImageSignature(format, mime, *bytes)) return std::unexpected(AssetError::DecodeFailed);
    return detail::DecodeImagePayload(format, *bytes);
}

} // namespace

} // namespace core

namespace core::detail {

Expected<AssetPayload, AssetError> DecodeGltf(ByteSpan raw) {
    auto data = ParseGltf(raw);
    if (!data) return std::unexpected(AssetError::DecodeFailed);
    auto summary = std::make_shared<DecodedModelSummary>();
    summary->mesh_count = data->meshes_count;
    summary->node_count = data->nodes_count;
    summary->material_count = data->materials_count;

    AssetPayload out{};
    out.format = kFormatGltf;
    out.custom = std::move(summary);
    return out;
}

} // namespace core::detail

namespace core {

Expected<DecodedGLTFTextures, AssetError> DecodeGltfTextures(ByteSpan raw, const GLTFRead& read) {
    const auto data = ParseGltf(raw);
    if (!data) return std::unexpected(AssetError::DecodeFailed);

    DecodedGLTFTextures result;
    std::vector<std::shared_ptr<const AssetPayload>> images(data->images_count);
    for (const auto& texture : std::span(data->textures, data->textures_count)) {
        const cgltf_image* source = texture.image;
        StrID format = kFormatImage;
        if (texture.has_webp) {
            source = texture.webp_image;
            format = kFormatWebp;
        } else if (texture.has_basisu) {
            source = texture.basisu_image;
            format = kFormatKtx2;
        }
        auto& payload = images[cgltf_image_index(data.get(), source)];
        if (!payload) {
            auto decoded = DecodeGltfImage(*data, *source, format, read);
            if (!decoded) return std::unexpected(decoded.error());
            payload = std::make_shared<AssetPayload>(std::move(*decoded));
        }
        if (payload->format != format) return std::unexpected(AssetError::DecodeFailed);
        result.textures.push_back(payload);
    }

    const auto index = [&](const cgltf_texture_view& view) -> Opt<usize> {
        if (!view.texture) return {};
        return cgltf_texture_index(data.get(), view.texture);
    };
    for (const auto& material : std::span(data->materials, data->materials_count)) {
        const auto& pbr = material.pbr_metallic_roughness;
        result.materials.push_back({index(pbr.base_color_texture), index(pbr.metallic_roughness_texture),
                                    index(material.normal_texture), index(material.occlusion_texture),
                                    index(material.emissive_texture)});
    }
    return result;
}

} // namespace core
