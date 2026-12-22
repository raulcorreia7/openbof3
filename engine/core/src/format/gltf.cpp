#include <engine/core/format_adapters.hpp>
#include <foundation/base/bytes.hpp>
#include <foundation/io/path.hpp>

#include "codecs.hpp"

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

namespace engine::core {

namespace {

Opt<Str> gltf_path(StrView uri) {
    Str path(uri);
    path.resize(cgltf_decode_uri(path.data()));
    if (path.find_first_of("%?#;\\") != Str::npos) return {};
    auto normalized = foundation::io::normalize_path(path);
    if (!normalized) return {};
    return *normalized;
}

int data_uri_hex_digit(char c) noexcept {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    return -1;
}

int data_uri_base64_symbol(char c) noexcept {
    if (c >= 'A' && c <= 'Z') return c - 'A';
    if (c >= 'a' && c <= 'z') return c - 'a' + 26;
    if (c >= '0' && c <= '9') return c - '0' + 52;
    if (c == '+') return 62;
    if (c == '/') return 63;
    return -1;
}

usize data_uri_padding(StrView encoded) noexcept {
    if (encoded.ends_with("==")) return 2u;
    if (encoded.ends_with('=')) return 1u;
    return 0u;
}

bool is_valid_base64(StrView encoded) noexcept {
    if (encoded.size() % 4u != 0u) return false;
    const usize padding = data_uri_padding(encoded);
    for (usize i = 0; i < encoded.size(); i += 4u) {
        const usize symbols = (i + 4u == encoded.size()) ? 4u - padding : 4u;
        for (usize j = 0; j < symbols; ++j) {
            if (data_uri_base64_symbol(encoded[i + j]) < 0) return false;
        }
        for (usize j = symbols; j < 4u; ++j) {
            if (encoded[i + j] != '=') return false;
        }
    }
    return true;
}

Opt<std::vector<byte>> decode_base64(StrView encoded) {
    if (!is_valid_base64(encoded)) return {};
    const usize padding = data_uri_padding(encoded);
    std::vector<byte> bytes((encoded.size() / 4u) * 3u - padding);
    usize out = 0u;
    for (usize i = 0; i < encoded.size(); i += 4u) {
        const bool is_last = i + 4u == encoded.size();
        const usize symbols = is_last ? 4u - padding : 4u;
        u32 accum = 0u;
        for (usize j = 0; j < symbols; ++j) {
            accum = (accum << 6u) | static_cast<u32>(data_uri_base64_symbol(encoded[i + j]));
        }
        for (usize j = symbols; j < 4u; ++j) accum <<= 6u;
        const usize produced = symbols - 1u;
        bytes[out++] = static_cast<byte>((accum >> 16u) & 0xFFu);
        if (produced >= 2u) bytes[out++] = static_cast<byte>((accum >> 8u) & 0xFFu);
        if (produced >= 3u) bytes[out++] = static_cast<byte>(accum & 0xFFu);
    }
    return bytes;
}

bool is_valid_percent_encoding(StrView encoded) noexcept {
    for (usize i = 0; i < encoded.size(); ++i) {
        if (encoded[i] != '%') continue;
        if (i + 2u >= encoded.size()) return false;
        if (data_uri_hex_digit(encoded[i + 1u]) < 0 || data_uri_hex_digit(encoded[i + 2u]) < 0) return false;
        i += 2u;
    }
    return true;
}

Opt<std::vector<byte>> decode_percent_encoded(StrView encoded) {
    if (!is_valid_percent_encoding(encoded)) return {};
    std::vector<byte> bytes;
    bytes.reserve(encoded.size());
    for (usize i = 0; i < encoded.size(); ++i) {
        const char c = encoded[i];
        if (c != '%') {
            bytes.push_back(static_cast<byte>(c));
            continue;
        }
        const int hi = data_uri_hex_digit(encoded[i + 1u]);
        const int lo = data_uri_hex_digit(encoded[i + 2u]);
        bytes.push_back(static_cast<byte>((hi << 4) | lo));
        i += 2u;
    }
    return bytes;
}

struct GltfDataUriView {
    StrView media_type;
    StrView payload;
    bool base64 = false;
};

Opt<GltfDataUriView> parse_gltf_data_uri(StrView uri) {
    if (!uri.starts_with("data:")) return {};
    const usize comma = uri.find(',');
    if (comma == StrView::npos) return {};
    StrView metadata = uri.substr(5u, comma - 5u);
    const bool base64 = metadata.ends_with(";base64");
    if (base64) metadata.remove_suffix(7u);
    const usize semicolon = metadata.find(';');
    return GltfDataUriView{metadata.substr(0u, semicolon), uri.substr(comma + 1u), base64};
}

using GltfDocument = std::unique_ptr<cgltf_data, decltype(&cgltf_free)>;

bool is_valid_gltf_uri(StrView uri) {
    if (!uri.starts_with("data:")) return gltf_path(uri).has_value();
    const auto parsed = parse_gltf_data_uri(uri);
    if (!parsed) return false;
    return parsed->base64 ? is_valid_base64(parsed->payload) : is_valid_percent_encoding(parsed->payload);
}

bool validate_gltf_buffers(const cgltf_data& data) {
    for (const auto& buffer : std::span(data.buffers, data.buffers_count)) {
        if (!buffer.uri && (&buffer != data.buffers || !data.bin || buffer.size > data.bin_size)) return false;
        if (buffer.uri && !is_valid_gltf_uri(buffer.uri)) return false;
    }
    return true;
}

bool validate_gltf_images(const cgltf_data& data) {
    return std::ranges::all_of(std::span(data.images, data.images_count), [](const auto& image) {
        return image.uri ? (!image.buffer_view && is_valid_gltf_uri(image.uri))
                         : (image.buffer_view != nullptr && image.mime_type != nullptr);
    });
}

bool validate_gltf_textures(const cgltf_data& data) {
    return std::ranges::all_of(std::span(data.textures, data.textures_count), [](const auto& texture) {
        return (!texture.has_webp || texture.webp_image != nullptr) &&
               (!texture.has_basisu || texture.basisu_image != nullptr) &&
               (texture.image != nullptr || texture.webp_image != nullptr || texture.basisu_image != nullptr);
    });
}

bool validate_gltf_resources(const cgltf_data& data) {
    return validate_gltf_buffers(data) && validate_gltf_images(data) && validate_gltf_textures(data);
}

GltfDocument parse_gltf(ByteSpan raw) {
    if (raw.empty()) return {nullptr, cgltf_free};
    cgltf_options options{};
    cgltf_data* parsed = nullptr;
    const auto rc = cgltf_parse(&options, raw.data(), raw.size(), &parsed);
    GltfDocument data(parsed, cgltf_free);
    if (rc != cgltf_result_success || !data || !data->asset.version || StrView(data->asset.version) != "2.0" ||
        cgltf_validate(data.get()) != cgltf_result_success)
        return {nullptr, cgltf_free};
    if (!validate_gltf_resources(*data)) return {nullptr, cgltf_free};
    return data;
}

} // namespace

namespace detail {

Expected<AssetPayload, AssetError> decode_gltf(ByteSpan raw) {
    auto data = parse_gltf(raw);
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

} // namespace detail

namespace {

Expected<std::vector<byte>, AssetError> read_gltf_uri(StrView uri, const GltfRead& read) {
    if (!uri.starts_with("data:")) {
        auto path = gltf_path(uri);
        if (!path || !read) return std::unexpected(AssetError::VfsError);
        return read(*path);
    }

    const auto parsed = parse_gltf_data_uri(uri);
    if (!parsed) return std::unexpected(AssetError::DecodeFailed);
    auto bytes = parsed->base64 ? decode_base64(parsed->payload) : decode_percent_encoded(parsed->payload);
    if (!bytes) return std::unexpected(AssetError::DecodeFailed);
    return std::move(*bytes);
}

Expected<ByteSpan, AssetError> read_gltf_image_bytes(const cgltf_data& data, const cgltf_image& image,
                                                     const GltfRead& read, std::vector<byte>& owned) {
    if (image.uri) {
        auto contents = read_gltf_uri(image.uri, read);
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
        auto contents = read_gltf_uri(buffer.uri, read);
        if (!contents) return std::unexpected(contents.error());
        owned = std::move(*contents);
        bytes = owned;
    } else {
        bytes = ByteSpan{static_cast<const byte*>(data.bin), data.bin_size};
    }
    if (bytes.size() < buffer.size) return std::unexpected(AssetError::DecodeFailed);
    return bytes.subspan(view.offset, view.size);
}

StrView expected_gltf_image_mime(StrId format, ByteSpan bytes) noexcept {
    if (format == kFormatKtx2) return "image/ktx2";
    if (format == kFormatWebp) return "image/webp";
    if (detail::has_png_signature(bytes)) return "image/png";
    return "image/jpeg";
}

bool valid_gltf_image_signature(StrId format, StrView mime, ByteSpan bytes) noexcept {
    constexpr usize kWebpHeaderSize = 12u;
    constexpr std::array<byte, 2> kJpegSoi{byte{0xFF}, byte{0xD8}};
    if (format == kFormatWebp) {
        return bytes.size() >= kWebpHeaderSize && std::memcmp(bytes.data(), "RIFF", 4u) == 0 &&
               std::memcmp(bytes.data() + 8u, "WEBP", 4u) == 0;
    }
    if (mime == "image/jpeg") {
        return bytes.size() >= kJpegSoi.size() && bytes[0] == kJpegSoi[0] && bytes[1] == kJpegSoi[1];
    }
    return true;
}

Expected<AssetPayload, AssetError> decode_gltf_image(const cgltf_data& data, const cgltf_image& image, StrId format,
                                                     const GltfRead& read) {
    std::vector<byte> owned;
    const auto bytes = read_gltf_image_bytes(data, image, read, owned);
    if (!bytes) return std::unexpected(bytes.error());

    const StrView mime = expected_gltf_image_mime(format, *bytes);
    if (image.mime_type && mime != StrView(image.mime_type)) return std::unexpected(AssetError::DecodeFailed);
    if (image.uri && StrView(image.uri).starts_with("data:")) {
        const auto data_uri = parse_gltf_data_uri(image.uri);
        if (!data_uri || data_uri->media_type != mime) return std::unexpected(AssetError::DecodeFailed);
    }
    if (format == kFormatKtx2) return detail::decode_ktx2(*bytes);
    if (!valid_gltf_image_signature(format, mime, *bytes)) return std::unexpected(AssetError::DecodeFailed);
    return detail::decode_image_payload(format, *bytes);
}
} // namespace

Expected<DecodedGltfTextures, AssetError> decode_gltf_textures(ByteSpan raw, const GltfRead& read) {
    const auto data = parse_gltf(raw);
    if (!data) return std::unexpected(AssetError::DecodeFailed);

    DecodedGltfTextures result;
    std::vector<std::shared_ptr<const AssetPayload>> images(data->images_count);
    for (const auto& texture : std::span(data->textures, data->textures_count)) {
        const cgltf_image* source = texture.image;
        StrId format = kFormatImage;
        if (texture.has_webp) {
            source = texture.webp_image;
            format = kFormatWebp;
        } else if (texture.has_basisu) {
            source = texture.basisu_image;
            format = kFormatKtx2;
        }
        auto& payload = images[cgltf_image_index(data.get(), source)];
        if (!payload) {
            auto decoded = decode_gltf_image(*data, *source, format, read);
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

} // namespace engine::core
