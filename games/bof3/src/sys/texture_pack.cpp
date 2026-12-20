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
#include <string_view>
#include <vector>

namespace bof3 {
namespace {
using namespace engine::types;
using Image = std::shared_ptr<const engine::core::DecodedImage>;
constexpr usize scale = 4;
constexpr usize max_encoded = 16 * 1024 * 1024;
constexpr usize max_snapshot = 1024 * 1024 * 1024;

enum class TextureFormat : u8 { png, raw };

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
    if (!dimension(id.width, 'x') || !dimension(id.height, '-')) return {};
    TextureFormat format{};
    if (name.size() == 20 && name.ends_with(".png"))
        format = TextureFormat::png;
    else if (name.size() == 21 && name.ends_with(".rgba"))
        format = TextureFormat::raw;
    else
        return {};
    const auto* begin = name.data();
    const auto hash = std::from_chars(begin, begin + 16, id.digest, 16);
    if (hash.ec != std::errc{} || hash.ptr != begin + 16 || name.find_first_of("ABCDEF") != std::string_view::npos)
        return {};
    return ParsedName{id, format};
}

std::optional<RawLayout> raw_layout(const TextureId& id) noexcept {
    const auto width = static_cast<u64>(id.width) * scale;
    const auto height = static_cast<u64>(id.height) * scale;
    const auto row = width * 4u;
    if (row == 0 || height > max_encoded / row || width > std::numeric_limits<u32>::max() ||
        height > std::numeric_limits<u32>::max())
        return {};
    return RawLayout{static_cast<u32>(width), static_cast<u32>(height), row * height};
}

Image decode_png(const engine::core::FormatAdapterRegistry& codecs, const TextureId& id, std::span<const byte> png) {
    if (png.size() < 33 || std::memcmp(png.data(), "\x89PNG\r\n\x1a\n", 8) != 0 ||
        std::memcmp(png.data() + 12, "IHDR", 4) != 0 ||
        std::memcmp(png.data() + png.size() - 12, "\0\0\0\0IEND\xae\x42\x60\x82", 12) != 0 ||
        (png[25] != byte{2} && png[25] != byte{6}))
        return {};
    if (foundation::base::load_be<u32>(png.data() + 16) != scale * id.width ||
        foundation::base::load_be<u32>(png.data() + 20) != scale * id.height)
        return {};
    const auto payload = codecs.decode(engine::core::kFormatPng, png);
    if (!payload) return {};
    return std::static_pointer_cast<const engine::core::DecodedImage>(payload->custom);
}

Image decode_raw(const TextureId& id, std::span<const byte> raw) {
    const auto layout = raw_layout(id);
    if (!layout || static_cast<u64>(raw.size()) != layout->bytes) return {};
    auto image = std::make_shared<engine::core::DecodedImage>();
    image->width = layout->width;
    image->height = layout->height;
    image->channels = 4;
    image->rgba8.assign(raw.begin(), raw.end());
    return image;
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
        auto image =
            source.format == TextureFormat::raw ? decode_raw(id, source.bytes) : decode_png(codecs, id, source.bytes);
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

std::expected<void, std::string> TexturePack::add(const foundation::io::mount& assets) {
    auto entries = assets.list("media/render");
    if (!entries) {
        if (entries.error() == foundation::io::vfs_error::not_found) return {};
        return std::unexpected("cannot list media/render");
    }
    ankerl::unordered_dense::set<TextureId, Hash> raw_textures;
    for (const auto& entry : *entries) {
        const auto parsed = parse_name(entry.name);
        if (!parsed || entry.directory) return std::unexpected("invalid texture name media/render/" + entry.name);
        if (parsed->format == TextureFormat::raw) raw_textures.insert(parsed->id);
    }
    if (!generation_) generation_ = std::make_shared<Generation>();
    auto& generation = *generation_;
    for (const auto& entry : *entries) {
        const auto parsed = parse_name(entry.name);
        if (!parsed) return std::unexpected("invalid texture name media/render/" + entry.name);
        if (parsed->format == TextureFormat::png && raw_textures.contains(parsed->id)) continue;
        const auto& id = parsed->id;
        const auto path = "media/render/" + entry.name;
        const auto info = assets.stat(path);
        if (!info || info->size > max_encoded) return std::unexpected("invalid texture size " + path);
        if (parsed->format == TextureFormat::raw) {
            const auto layout = raw_layout(id);
            if (!layout || info->size != layout->bytes) return std::unexpected("invalid texture size " + path);
        }
        auto& file = generation.files[id];
        generation.bytes -= file.bytes.size();
        if (info->size > max_snapshot - generation.bytes) return std::unexpected("texture packs exceed 1 GiB");
        auto source = assets.open(path);
        if (!source || (*source)->size() != info->size) return std::unexpected("cannot open " + path);
        // Keep the validated bytes, so edits or archive replacements cannot change an active world.
        file.bytes = std::vector<byte>(static_cast<usize>(info->size));
        if (!foundation::io::read_exact(**source, 0, file.bytes)) return std::unexpected("cannot read " + path);
        file.format = parsed->format;
        const auto image = parsed->format == TextureFormat::raw ? decode_raw(id, file.bytes)
                                                                : decode_png(generation.codecs, id, file.bytes);
        if (!image)
            return std::unexpected(parsed->format == TextureFormat::raw ? "expected a 4x RGBA raw texture at " + path
                                                                        : "expected a 4x RGB or RGBA PNG at " + path);
        generation.dimensions.insert((u64{id.width} << 32u) | id.height);
        generation.bytes += file.bytes.size();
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
