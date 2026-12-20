#include "texture_pack.hpp"

#include <engine/core/format_adapters.hpp>
#include <engine/core/lru_cache.hpp>
#include <foundation/base/hash.hpp>
#include <foundation/io/vfs.hpp>

#include <ankerl/unordered_dense.h>
#include <charconv>
#include <cstring>
#include <limits>
#include <mutex>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace bof3 {
namespace {
using namespace engine::types;
using Image = std::shared_ptr<const engine::core::DecodedImage>;
constexpr usize scale = 4;
constexpr usize max_encoded = 16 * 1024 * 1024;
constexpr usize max_snapshot = 1024 * 1024 * 1024;
// Mirrors the engine format-adapter guard so oversized keys fail before decoding.
constexpr u64 max_image_dimension = 16384;
constexpr u64 max_image_pixels = u64{64} * 1024 * 1024;

enum class TextureFormat : u8 { png, jpeg, bmp, gif, tga, webp, qoi, ktx2, raw };

struct TextureId {
    u32 width;
    u32 height;
    u64 digest;
    bool operator==(const TextureId&) const = default;
};

struct ParsedName {
    TextureId id;
    TextureFormat format{};
};

struct RawLayout {
    u32 width;
    u32 height;
    u64 bytes;
};

struct Hash {
    usize operator()(const TextureId& id) const noexcept { return static_cast<usize>(id.digest); }
};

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

std::optional<ParsedName> parse_name(std::string_view name) {
    TextureId id{};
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

std::optional<RawLayout> layout_for(const TextureId& id, u64 max_bytes, u64 max_dimension) noexcept {
    const u64 width = static_cast<u64>(id.width) * scale;
    const u64 height = static_cast<u64>(id.height) * scale;
    if (width == 0 || height == 0 || width > max_dimension || height > max_dimension ||
        width > std::numeric_limits<u32>::max() || height > std::numeric_limits<u32>::max())
        return {};
    const u64 row = width * 4u;
    if (row == 0 || height > max_bytes / row) return {};
    return RawLayout{static_cast<u32>(width), static_cast<u32>(height), row * height};
}

std::optional<RawLayout> raw_layout(const TextureId& id) noexcept {
    return layout_for(id, max_encoded, std::numeric_limits<u32>::max());
}

std::optional<RawLayout> image_layout(const TextureId& id) noexcept {
    return layout_for(id, max_image_pixels * 4u, max_image_dimension);
}

u8 byte_at(std::span<const byte> bytes, usize offset) noexcept {
    return std::to_integer<u8>(bytes[offset]);
}

// Cheap extension/content agreement; adapters own full format validation and dimension parsing.
bool matches_format(TextureFormat format, std::span<const byte> bytes) noexcept {
    switch (format) {
    case TextureFormat::png:
        return bytes.size() >= 33u && std::memcmp(bytes.data(), "\x89PNG\r\n\x1a\n", 8) == 0 &&
               std::memcmp(bytes.data() + 12, "IHDR", 4) == 0 &&
               std::memcmp(bytes.data() + bytes.size() - 12, "\0\0\0\0IEND\xae\x42\x60\x82", 12) == 0 &&
               (bytes[25] == byte{2} || bytes[25] == byte{6});
    case TextureFormat::jpeg:
        return bytes.size() >= 2u && byte_at(bytes, 0) == 0xffu && byte_at(bytes, 1) == 0xd8u;
    case TextureFormat::bmp:
        return bytes.size() >= 2u && std::memcmp(bytes.data(), "BM", 2) == 0;
    case TextureFormat::gif:
        return bytes.size() >= 6u &&
               (std::memcmp(bytes.data(), "GIF87a", 6) == 0 || std::memcmp(bytes.data(), "GIF89a", 6) == 0);
    case TextureFormat::webp:
        return bytes.size() >= 12u && std::memcmp(bytes.data(), "RIFF", 4) == 0 &&
               std::memcmp(bytes.data() + 8, "WEBP", 4) == 0;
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

engine::core::StrId adapter_id(TextureFormat format) noexcept {
    using namespace engine::core;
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

Image decode_image(const engine::core::FormatAdapterRegistry& codecs, TextureFormat format, const RawLayout& layout,
                   std::span<const byte> bytes) {
    if (!matches_format(format, bytes)) return {};
    const auto payload = codecs.decode(adapter_id(format), bytes);
    if (!payload) return {};
    auto image = std::static_pointer_cast<const engine::core::DecodedImage>(payload->custom);
    if (!image || image->channels != 4u || !same_dimensions(image->width, image->height, layout) ||
        static_cast<u64>(image->rgba8.size()) != layout.bytes)
        return {};
    return image;
}

Image decode_ktx2(const engine::core::FormatAdapterRegistry& codecs, const RawLayout& layout,
                  std::span<const byte> bytes) {
    const auto payload = codecs.decode(engine::core::kFormatKtx2, bytes);
    if (!payload) return {};
    const auto header = std::static_pointer_cast<const engine::core::DecodedKtx2Header>(payload->custom);
    if (!header || !same_dimensions(header->pixel_width, header->pixel_height, layout) ||
        static_cast<u64>(header->rgba8_level0.size()) != layout.bytes)
        return {};
    auto image = std::make_shared<engine::core::DecodedImage>();
    image->width = layout.width;
    image->height = layout.height;
    image->channels = 4;
    image->rgba8 = header->rgba8_level0;
    return image;
}

Image decode_source(const engine::core::FormatAdapterRegistry& codecs, TextureFormat format, const RawLayout& layout,
                    std::span<const byte> bytes) {
    if (format == TextureFormat::raw) {
        if (static_cast<u64>(bytes.size()) != layout.bytes) return {};
        auto image = std::make_shared<engine::core::DecodedImage>();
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
} // namespace

struct TexturePack::Generation {
    struct Source {
        std::vector<byte> bytes;
        TextureFormat format{};
    };
    engine::core::FormatAdapterRegistry codecs;
    ankerl::unordered_dense::map<TextureId, Source, Hash> files;
    ankerl::unordered_dense::set<u64> dimensions;
    usize bytes{};
    std::mutex mutex;
    engine::core::BoundedLruCache<TextureId, Image, Hash> cache{1024, 64 * 1024 * 1024};

    Generation() { engine::core::register_standard_format_adapters(codecs); }

    Image lookup(const TextureId& id) {
        const auto found = files.find(id);
        if (found == files.end()) return {};
        std::scoped_lock lock(mutex);
        if (const auto* hit = cache.find(id)) return *hit;
        const auto& source = found->second;
        const auto layout = source.format == TextureFormat::raw ? raw_layout(id) : image_layout(id);
        auto image = layout ? decode_source(codecs, source.format, *layout, source.bytes) : Image{};
        if (image) cache.put(id, image, image->rgba8.size());
        return image;
    }
};

bool TexturePack::empty() const noexcept {
    return !generation_ || generation_->files.empty();
}

bool TexturePack::contains(u32 width, u32 height) const noexcept {
    return generation_ && generation_->dimensions.contains((u64{width} << 32u) | height);
}

std::expected<TexturePack, std::string> TexturePack::load(std::span<const Layer> layers) {
    TexturePack result;
    for (const auto& layer : layers) {
        if (!layer.assets) return std::unexpected("missing texture mount");
        if (auto added = result.add(*layer.assets, layer.png_only); !added)
            return std::unexpected(std::string(layer.name) + ": " + added.error());
    }
    return result;
}

std::expected<void, std::string> TexturePack::add(const foundation::io::mount& assets, bool png_only) {
    auto entries = assets.list("media/render");
    if (!entries) {
        if (entries.error() == foundation::io::vfs_error::not_found) return {};
        return std::unexpected("cannot list media/render");
    }

    struct LayerFile {
        usize index;
        TextureFormat format;
    };
    // One chosen file per texture id and layer. Raw beats PNG; any other same-layer alternate is ambiguous.
    std::vector<ParsedName> parsed;
    parsed.reserve(entries->size());
    ankerl::unordered_dense::map<TextureId, LayerFile, Hash> chosen;
    chosen.reserve(entries->size());
    for (usize i = 0; i < entries->size(); ++i) {
        const auto& entry = (*entries)[i];
        const auto name = parse_name(entry.name);
        if (!name || entry.directory) return std::unexpected("invalid texture name media/render/" + entry.name);
        if (png_only && name->format != TextureFormat::png)
            return std::unexpected("strict PNG texture packs cannot include media/render/" + entry.name);
        parsed.push_back(*name);
        const auto [it, inserted] = chosen.emplace(name->id, LayerFile{i, name->format});
        if (inserted) continue;
        if (it->second.format == TextureFormat::raw && name->format == TextureFormat::png) continue;
        if (it->second.format == TextureFormat::png && name->format == TextureFormat::raw) {
            it->second = LayerFile{i, name->format};
            continue;
        }
        return std::unexpected("ambiguous texture media/render/" + (*entries)[it->second.index].name + " and " +
                               entry.name);
    }

    if (!generation_) generation_ = std::make_shared<Generation>();
    auto& generation = *generation_;
    for (usize i = 0; i < entries->size(); ++i) {
        const auto& entry = (*entries)[i];
        const auto& parsed_name = parsed[i];
        const auto selected = chosen.find(parsed_name.id);
        if (selected == chosen.end() || selected->second.index != i) continue;
        const auto& id = parsed_name.id;
        const auto format = parsed_name.format;
        const auto path = "media/render/" + entry.name;
        const auto info = assets.stat(path);
        if (!info || info->size > max_encoded) return std::unexpected("invalid texture size " + path);
        const auto layout = format == TextureFormat::raw ? raw_layout(id) : image_layout(id);
        if (!layout || (format == TextureFormat::raw && info->size != layout->bytes))
            return std::unexpected("invalid texture size " + path);
        auto source = assets.open(path);
        if (!source || (*source)->size() != info->size) return std::unexpected("cannot open " + path);
        // Keep the validated bytes, so edits or archive replacements cannot change an active world.
        std::vector<byte> bytes(static_cast<usize>(info->size));
        if (!foundation::io::read_exact(**source, 0, bytes)) return std::unexpected("cannot read " + path);
        auto image = decode_source(generation.codecs, format, *layout, bytes);
        if (!image) return std::unexpected(invalid_texture_message(format, path));

        const auto existing = generation.files.find(id);
        const auto previous_bytes = existing == generation.files.end() ? usize{} : existing->second.bytes.size();
        const auto retained_bytes = generation.bytes - previous_bytes;
        if (bytes.size() > max_snapshot - retained_bytes) return std::unexpected("texture packs exceed 1 GiB");
        auto& file = generation.files[id];
        file.bytes = std::move(bytes);
        file.format = format;
        generation.bytes = retained_bytes + file.bytes.size();
        generation.dimensions.insert((u64{id.width} << 32u) | id.height);
        generation.cache.put(id, image, image->rgba8.size());
    }
    return {};
}

bool TexturePack::resolve(u32 width, u32 height, const u32* native, u32* output) const noexcept try {
    if (!native || !output || !contains(width, height)) return false;
    const auto count = static_cast<usize>(width) * height;
    if (count > max_snapshot / sizeof(u32)) return false;
    const auto digest = foundation::base::fnv1a64(std::as_bytes(std::span(native, count)));
    const auto image = generation_->lookup({width, height, digest});
    if (!image) return false;
    std::memcpy(output, image->rgba8.data(), image->rgba8.size());
    // Native zero is transparent. Preserve the source alpha for all other samples.
    for (usize y = 0; y < image->height; ++y) {
        const auto* row = native + y / scale * width;
        for (usize x = 0; x < image->width; ++x, ++output) {
            const auto pixel = row[x / scale];
            *output = pixel == 0 ? 0 : (*output & 0x00ffffffu) | (pixel & 0xff000000u);
        }
    }
    return true;
} catch (const std::exception&) {
    return false;
}

} // namespace bof3
