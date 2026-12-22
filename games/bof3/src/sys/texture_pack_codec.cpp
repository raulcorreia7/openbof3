#include "texture_pack_codec.hpp"

#include <charconv>
#include <cstring>
#include <limits>

namespace bof3::texture_detail {
namespace {

std::optional<TextureFormat> extension_format(std::string_view extension) noexcept {
    if (extension == ".png") return TextureFormat::png;
    if (extension == ".jpg" || extension == ".jpeg") return TextureFormat::jpeg;
    if (extension == ".bmp") return TextureFormat::bmp;
    if (extension == ".gif") return TextureFormat::gif;
    if (extension == ".tga") return TextureFormat::tga;
    if (extension == ".webp") return TextureFormat::webp;
    if (extension == ".qoi") return TextureFormat::qoi;
    if (extension == ".ktx2") return TextureFormat::ktx2;
    if (extension == ".rgba") return TextureFormat::raw;
    return {};
}

std::optional<RawLayout> layout_for(const TextureID& id, u64 max_bytes, u64 max_dimension) noexcept {
    const u64 width = static_cast<u64>(id.width) * scale;
    const u64 height = static_cast<u64>(id.height) * scale;
    if (width == 0 || height == 0 || width > max_dimension || height > max_dimension ||
        width > std::numeric_limits<u32>::max() || height > std::numeric_limits<u32>::max())
        return {};
    const u64 row = width * 4u;
    if (row == 0 || height > max_bytes / row) return {};
    return RawLayout{static_cast<u32>(width), static_cast<u32>(height), row * height};
}

u8 byte_at(std::span<const byte> bytes, usize offset) noexcept {
    return std::to_integer<u8>(bytes[offset]);
}

bool matches_png(std::span<const byte> bytes) noexcept {
    return bytes.size() >= 33u && std::memcmp(bytes.data(), "\x89PNG\r\n\x1a\n", 8) == 0 &&
           std::memcmp(bytes.data() + 12, "IHDR", 4) == 0 &&
           std::memcmp(bytes.data() + bytes.size() - 12, "\0\0\0\0IEND\xae\x42\x60\x82", 12) == 0 &&
           (bytes[25] == byte{2} || bytes[25] == byte{6});
}

bool matches_gif(std::span<const byte> bytes) noexcept {
    return bytes.size() >= 6u &&
           (std::memcmp(bytes.data(), "GIF87a", 6) == 0 || std::memcmp(bytes.data(), "GIF89a", 6) == 0);
}

bool matches_webp(std::span<const byte> bytes) noexcept {
    return bytes.size() >= 12u && std::memcmp(bytes.data(), "RIFF", 4) == 0 &&
           std::memcmp(bytes.data() + 8, "WEBP", 4) == 0;
}

// Cheap extension/content agreement; adapters own full format validation and dimension parsing.
bool matches_format(TextureFormat format, std::span<const byte> bytes) noexcept {
    switch (format) {
    case TextureFormat::png:
        return matches_png(bytes);
    case TextureFormat::jpeg:
        return bytes.size() >= 2u && byte_at(bytes, 0) == 0xffu && byte_at(bytes, 1) == 0xd8u;
    case TextureFormat::bmp:
        return bytes.size() >= 2u && std::memcmp(bytes.data(), "BM", 2) == 0;
    case TextureFormat::gif:
        return matches_gif(bytes);
    case TextureFormat::webp:
        return matches_webp(bytes);
    case TextureFormat::qoi:
        return bytes.size() >= 4u && std::memcmp(bytes.data(), "qoif", 4) == 0;
    case TextureFormat::tga:
        return bytes.size() >= 18u;
    case TextureFormat::ktx2:
        return true;
    case TextureFormat::raw:
        return false;
    }
    return false;
}

core::StrID adapter_id(TextureFormat format) noexcept {
    switch (format) {
    case TextureFormat::png:
        return kFormatPng;
    case TextureFormat::jpeg:
        return kFormatJpeg;
    case TextureFormat::bmp:
        return kFormatBmp;
    case TextureFormat::gif:
        return kFormatGif;
    case TextureFormat::tga:
        return kFormatTga;
    case TextureFormat::webp:
        return kFormatWebp;
    case TextureFormat::qoi:
        return kFormatQoi;
    case TextureFormat::raw:
    case TextureFormat::ktx2:
        break;
    }
    return kFormatImage;
}

bool same_dimensions(u32 width, u32 height, const RawLayout& layout) noexcept {
    return width == layout.width && height == layout.height;
}

Image decode_image(const core::FormatAdapterRegistry& codecs, TextureFormat format, const RawLayout& layout,
                   std::span<const byte> bytes) {
    if (!matches_format(format, bytes)) return {};
    const auto payload = codecs.decode(adapter_id(format), bytes);
    if (!payload) return {};
    auto image = std::static_pointer_cast<const core::DecodedImage>(payload->custom);
    if (!image || image->channels != 4u || !same_dimensions(image->width, image->height, layout) ||
        static_cast<u64>(image->rgba8.size()) != layout.bytes)
        return {};
    return image;
}

Image decode_ktx2(const core::FormatAdapterRegistry& codecs, const RawLayout& layout, std::span<const byte> bytes) {
    const auto payload = codecs.decode(core::kFormatKtx2, bytes);
    if (!payload) return {};
    const auto header = std::static_pointer_cast<const core::DecodedKTX2Header>(payload->custom);
    if (!header || !same_dimensions(header->pixel_width, header->pixel_height, layout) ||
        static_cast<u64>(header->rgba8_level0.size()) != layout.bytes)
        return {};
    auto image = std::make_shared<core::DecodedImage>();
    image->width = layout.width;
    image->height = layout.height;
    image->channels = 4;
    image->rgba8 = header->rgba8_level0;
    return image;
}

} // namespace

std::optional<ParsedName> parse_name(std::string_view name) {
    TextureID id{};
    auto dimension = [&](u32& value, char delimiter) {
        const auto end = name.find(delimiter);
        if (end == std::string_view::npos || end == 0 || name.front() == '0') return false;
        const auto* begin = name.data();
        const auto result = std::from_chars(begin, begin + end, value);
        if (result.ec != std::errc{} || result.ptr != begin + end) return false;
        name.remove_prefix(end + 1);
        return true;
    };
    if (!dimension(id.width, 'x') || !dimension(id.height, '-') || name.size() <= 16 || name[16] != '.') return {};
    const auto format = extension_format(name.substr(16));
    if (!format) return {};
    const auto digest = name.substr(0, 16);
    if (digest.find_first_of("ABCDEF") != std::string_view::npos) return {};
    const auto hash = std::from_chars(digest.data(), digest.data() + digest.size(), id.digest, 16);
    if (hash.ec != std::errc{} || hash.ptr != digest.data() + digest.size()) return {};
    return ParsedName{id, *format};
}

std::optional<RawLayout> raw_layout(const TextureID& id) noexcept {
    return layout_for(id, max_encoded, std::numeric_limits<u32>::max());
}

std::optional<RawLayout> image_layout(const TextureID& id) noexcept {
    return layout_for(id, max_image_pixels * 4u, max_image_dimension);
}

Image decode_source(const core::FormatAdapterRegistry& codecs, TextureFormat format, const RawLayout& layout,
                    std::span<const byte> bytes) {
    if (format == TextureFormat::raw) {
        if (static_cast<u64>(bytes.size()) != layout.bytes) return {};
        auto image = std::make_shared<core::DecodedImage>();
        image->width = layout.width;
        image->height = layout.height;
        image->channels = 4;
        image->rgba8.assign(bytes.begin(), bytes.end());
        return image;
    }
    if (format == TextureFormat::ktx2) return decode_ktx2(codecs, layout, bytes);
    return decode_image(codecs, format, layout, bytes);
}

std::string invalid_texture_message(TextureFormat format, const std::string& path) {
    switch (format) {
    case TextureFormat::png:
        return "expected a 4x RGB or RGBA PNG at " + path;
    case TextureFormat::jpeg:
        return "expected a 4x JPEG texture at " + path;
    case TextureFormat::bmp:
        return "expected a 4x BMP texture at " + path;
    case TextureFormat::gif:
        return "expected a 4x GIF texture at " + path;
    case TextureFormat::tga:
        return "expected a 4x TGA texture at " + path;
    case TextureFormat::webp:
        return "expected a 4x WebP texture at " + path;
    case TextureFormat::qoi:
        return "expected a 4x QOI texture at " + path;
    case TextureFormat::ktx2:
        return "expected a 4x RGBA8 KTX2 texture at " + path;
    case TextureFormat::raw:
        return "expected a 4x RGBA raw texture at " + path;
    }
    return "expected a 4x texture at " + path;
}

} // namespace bof3::texture_detail
