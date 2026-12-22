#include "texture_pack_codec.hpp"

#include <charconv>
#include <cstring>
#include <limits>

namespace bof3::texture_detail {
namespace {

std::optional<TextureFormat> ExtensionFormat(std::string_view extension) noexcept {
    if (extension == ".png") return TextureFormat::Png;
    if (extension == ".jpg" || extension == ".jpeg") return TextureFormat::Jpeg;
    if (extension == ".bmp") return TextureFormat::Bmp;
    if (extension == ".gif") return TextureFormat::Gif;
    if (extension == ".tga") return TextureFormat::Tga;
    if (extension == ".webp") return TextureFormat::Webp;
    if (extension == ".qoi") return TextureFormat::Qoi;
    if (extension == ".ktx2") return TextureFormat::Ktx2;
    if (extension == ".rgba") return TextureFormat::Raw;
    return {};
}

std::optional<RawLayout> LayoutFor(const TextureID& id, u64 max_bytes, u64 max_dimension) noexcept {
    const u64 width = static_cast<u64>(id.width) * kScale;
    const u64 height = static_cast<u64>(id.height) * kScale;
    if (width == 0 || height == 0 || width > max_dimension || height > max_dimension ||
        width > std::numeric_limits<u32>::max() || height > std::numeric_limits<u32>::max())
        return {};
    const u64 row = width * 4u;
    if (row == 0 || height > max_bytes / row) return {};
    return RawLayout{static_cast<u32>(width), static_cast<u32>(height), row * height};
}

u8 ByteAt(std::span<const byte> bytes, usize offset) noexcept {
    return std::to_integer<u8>(bytes[offset]);
}

bool MatchesPng(std::span<const byte> bytes) noexcept {
    return bytes.size() >= 33u && std::memcmp(bytes.data(), "\x89PNG\r\n\x1a\n", 8) == 0 &&
           std::memcmp(bytes.data() + 12, "IHDR", 4) == 0 &&
           std::memcmp(bytes.data() + bytes.size() - 12, "\0\0\0\0IEND\xae\x42\x60\x82", 12) == 0 &&
           (bytes[25] == byte{2} || bytes[25] == byte{6});
}

bool MatchesGif(std::span<const byte> bytes) noexcept {
    return bytes.size() >= 6u &&
           (std::memcmp(bytes.data(), "GIF87a", 6) == 0 || std::memcmp(bytes.data(), "GIF89a", 6) == 0);
}

bool MatchesWebp(std::span<const byte> bytes) noexcept {
    return bytes.size() >= 12u && std::memcmp(bytes.data(), "RIFF", 4) == 0 &&
           std::memcmp(bytes.data() + 8, "WEBP", 4) == 0;
}

// Cheap extension/content agreement; adapters own full format validation and dimension parsing.
bool MatchesFormat(TextureFormat format, std::span<const byte> bytes) noexcept {
    switch (format) {
    case TextureFormat::Png:
        return MatchesPng(bytes);
    case TextureFormat::Jpeg:
        return bytes.size() >= 2u && ByteAt(bytes, 0) == 0xffu && ByteAt(bytes, 1) == 0xd8u;
    case TextureFormat::Bmp:
        return bytes.size() >= 2u && std::memcmp(bytes.data(), "BM", 2) == 0;
    case TextureFormat::Gif:
        return MatchesGif(bytes);
    case TextureFormat::Webp:
        return MatchesWebp(bytes);
    case TextureFormat::Qoi:
        return bytes.size() >= 4u && std::memcmp(bytes.data(), "qoif", 4) == 0;
    case TextureFormat::Tga:
        return bytes.size() >= 18u;
    case TextureFormat::Ktx2:
        return true;
    case TextureFormat::Raw:
        return false;
    }
    return false;
}

core::StrID AdapterId(TextureFormat format) noexcept {
    switch (format) {
    case TextureFormat::Png:
        return kFormatPng;
    case TextureFormat::Jpeg:
        return kFormatJpeg;
    case TextureFormat::Bmp:
        return kFormatBmp;
    case TextureFormat::Gif:
        return kFormatGif;
    case TextureFormat::Tga:
        return kFormatTga;
    case TextureFormat::Webp:
        return kFormatWebp;
    case TextureFormat::Qoi:
        return kFormatQoi;
    case TextureFormat::Raw:
    case TextureFormat::Ktx2:
        break;
    }
    return kFormatImage;
}

bool SameDimensions(u32 width, u32 height, const RawLayout& layout) noexcept {
    return width == layout.width && height == layout.height;
}

Image DecodeImage(const core::FormatRegistry& codecs, TextureFormat format, const RawLayout& layout,
                  std::span<const byte> bytes) {
    if (!MatchesFormat(format, bytes)) return {};
    const auto payload = codecs.Decode(AdapterId(format), bytes);
    if (!payload) return {};
    auto image = std::static_pointer_cast<const core::DecodedImage>(payload->custom);
    if (!image || image->channels != 4u || !SameDimensions(image->width, image->height, layout) ||
        static_cast<u64>(image->rgba8.size()) != layout.bytes)
        return {};
    return image;
}

Image DecodeKtx2(const core::FormatRegistry& codecs, const RawLayout& layout, std::span<const byte> bytes) {
    const auto payload = codecs.Decode(core::kFormatKtx2, bytes);
    if (!payload) return {};
    const auto header = std::static_pointer_cast<const core::DecodedKTX2Header>(payload->custom);
    if (!header || !SameDimensions(header->pixel_width, header->pixel_height, layout) ||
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

std::optional<ParsedName> ParseName(std::string_view name) {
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
    const auto format = ExtensionFormat(name.substr(16));
    if (!format) return {};
    const auto digest = name.substr(0, 16);
    if (digest.find_first_of("ABCDEF") != std::string_view::npos) return {};
    const auto hash = std::from_chars(digest.data(), digest.data() + digest.size(), id.digest, 16);
    if (hash.ec != std::errc{} || hash.ptr != digest.data() + digest.size()) return {};
    return ParsedName{id, *format};
}

std::optional<RawLayout> ComputeRawLayout(const TextureID& id) noexcept {
    return LayoutFor(id, kMaxEncoded, std::numeric_limits<u32>::max());
}

std::optional<RawLayout> ComputeImageLayout(const TextureID& id) noexcept {
    return LayoutFor(id, kMaxImagePixels * 4u, kMaxImageDimension);
}

Image DecodeSource(const core::FormatRegistry& codecs, TextureFormat format, const RawLayout& layout,
                   std::span<const byte> bytes) {
    if (format == TextureFormat::Raw) {
        if (static_cast<u64>(bytes.size()) != layout.bytes) return {};
        auto image = std::make_shared<core::DecodedImage>();
        image->width = layout.width;
        image->height = layout.height;
        image->channels = 4;
        image->rgba8.assign(bytes.begin(), bytes.end());
        return image;
    }
    if (format == TextureFormat::Ktx2) return DecodeKtx2(codecs, layout, bytes);
    return DecodeImage(codecs, format, layout, bytes);
}

std::string InvalidTextureMessage(TextureFormat format, const std::string& path) {
    switch (format) {
    case TextureFormat::Png:
        return "expected a 4x RGB or RGBA PNG at " + path;
    case TextureFormat::Jpeg:
        return "expected a 4x JPEG texture at " + path;
    case TextureFormat::Bmp:
        return "expected a 4x BMP texture at " + path;
    case TextureFormat::Gif:
        return "expected a 4x GIF texture at " + path;
    case TextureFormat::Tga:
        return "expected a 4x TGA texture at " + path;
    case TextureFormat::Webp:
        return "expected a 4x WebP texture at " + path;
    case TextureFormat::Qoi:
        return "expected a 4x QOI texture at " + path;
    case TextureFormat::Ktx2:
        return "expected a 4x RGBA8 KTX2 texture at " + path;
    case TextureFormat::Raw:
        return "expected a 4x RGBA raw texture at " + path;
    }
    return "expected a 4x texture at " + path;
}

} // namespace bof3::texture_detail
