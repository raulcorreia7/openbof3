#include "texture_pack.hpp"

#include <engine/base/hash.hpp>
#include <engine/base/io/vfs.hpp>
#include <engine/base/lru_cache.hpp>

#include "texture_pack_codec.hpp"

#include <ankerl/unordered_dense.h>
#include <cstring>
#include <mutex>
#include <utility>
#include <vector>

namespace bof3 {
namespace {

using namespace texture_detail;

constexpr usize kTextureCacheMaxEntries = 1024u;
constexpr usize kTextureCacheMaxBytes = 64u * 1024u * 1024u;
constexpr u32 kDimensionPackShift = 32u;
constexpr u32 kRgbMask = 0x00ffffffu;
constexpr u32 kAlphaMask = 0xff000000u;

struct LayerFile {
    usize index;
    TextureFormat format;
};

struct LayerSelection {
    std::vector<ParsedName> parsed;
    ankerl::unordered_dense::map<TextureID, LayerFile, Hash> chosen;
};

std::expected<LayerSelection, std::string> SelectLayerFiles(std::span<const io::DirEntry> entries, bool png_only) {
    // One chosen file per texture id and layer. Raw beats PNG; any other same-layer alternate is ambiguous.
    LayerSelection out;
    out.parsed.reserve(entries.size());
    out.chosen.reserve(entries.size());
    for (usize i = 0; i < entries.size(); ++i) {
        const auto& entry = entries[i];
        const auto name = ParseName(entry.name);
        if (!name || entry.directory) return std::unexpected("invalid texture name media/render/" + entry.name);
        if (png_only && name->format != TextureFormat::Png)
            return std::unexpected("strict PNG texture packs cannot include media/render/" + entry.name);
        out.parsed.push_back(*name);
        const auto [it, inserted] = out.chosen.emplace(name->id, LayerFile{i, name->format});
        if (inserted) continue;
        if (it->second.format == TextureFormat::Raw && name->format == TextureFormat::Png) continue;
        if (it->second.format == TextureFormat::Png && name->format == TextureFormat::Raw) {
            it->second = LayerFile{i, name->format};
            continue;
        }
        return std::unexpected("ambiguous texture media/render/" + entries[it->second.index].name + " and " +
                               entry.name);
    }
    return out;
}

} // namespace

struct TexturePack::Generation {
    struct Source {
        std::vector<byte> bytes;
        TextureFormat format{};
    };
    core::FormatRegistry codecs;
    ankerl::unordered_dense::map<TextureID, Source, Hash> files;
    ankerl::unordered_dense::set<u64> dimensions;
    usize bytes{};
    std::mutex mutex;
    core::BoundedLRUCache<TextureID, Image, Hash> cache{kTextureCacheMaxEntries, kTextureCacheMaxBytes};

    Generation() { core::RegisterStandardFormatAdapters(codecs); }

    Image Lookup(const TextureID& id) {
        const auto found = files.find(id);
        if (found == files.end()) return {};
        std::scoped_lock lock(mutex);
        if (const auto* hit = cache.find(id)) return *hit;
        const auto& source = found->second;
        const auto layout = source.format == TextureFormat::Raw ? ComputeRawLayout(id) : ComputeImageLayout(id);
        auto image = layout ? DecodeSource(codecs, source.format, *layout, source.bytes) : Image{};
        if (image) cache.Put(id, image, image->rgba8.size());
        return image;
    }

    std::expected<void, std::string> LoadEntry(const io::Mount& assets, const io::DirEntry& entry,
                                               const ParsedName& parsed_name) {
        const auto& id = parsed_name.id;
        const auto format = parsed_name.format;
        const auto path = "media/render/" + entry.name;
        const auto info = assets.Stat(path);
        if (!info || info->size > kMaxEncoded) return std::unexpected("invalid texture size " + path);
        const auto layout = format == TextureFormat::Raw ? ComputeRawLayout(id) : ComputeImageLayout(id);
        if (!layout || (format == TextureFormat::Raw && info->size != layout->bytes))
            return std::unexpected("invalid texture size " + path);
        auto source = assets.Open(path);
        if (!source || (*source)->size() != info->size) return std::unexpected("cannot open " + path);
        // Keep the validated bytes, so edits or archive replacements cannot change an active world.
        std::vector<byte> raw(static_cast<usize>(info->size));
        if (!io::ReadExact(**source, 0, raw)) return std::unexpected("cannot read " + path);
        auto image = DecodeSource(codecs, format, *layout, raw);
        if (!image) return std::unexpected(InvalidTextureMessage(format, path));

        const auto existing = files.find(id);
        const auto previous_bytes = existing == files.end() ? usize{} : existing->second.bytes.size();
        const auto retained_bytes = bytes - previous_bytes;
        if (raw.size() > kMaxSnapshot - retained_bytes) return std::unexpected("texture packs exceed 1 GiB");
        auto& file = files[id];
        file.bytes = std::move(raw);
        file.format = format;
        bytes = retained_bytes + file.bytes.size();
        dimensions.insert((u64{id.width} << kDimensionPackShift) | id.height);
        cache.Put(id, image, image->rgba8.size());
        return {};
    }
};

bool TexturePack::empty() const noexcept {
    return !m_generation || m_generation->files.empty();
}

bool TexturePack::contains(u32 width, u32 height) const noexcept {
    return m_generation && m_generation->dimensions.contains((u64{width} << kDimensionPackShift) | height);
}

std::expected<TexturePack, std::string> TexturePack::Load(std::span<const Layer> layers) {
    TexturePack result;
    for (const auto& layer : layers) {
        if (!layer.assets) return std::unexpected("missing texture mount");
        if (auto added = result.Add(*layer.assets, layer.png_only); !added)
            return std::unexpected(std::string(layer.name) + ": " + added.error());
    }
    return result;
}

std::expected<void, std::string> TexturePack::Add(const io::Mount& assets, bool png_only) {
    auto entries = assets.List("media/render");
    if (!entries) {
        if (entries.error() == io::VfsError::NotFound) return {};
        return std::unexpected("cannot list media/render");
    }
    auto selection = SelectLayerFiles(*entries, png_only);
    if (!selection) return std::unexpected(std::move(selection.error()));

    if (!m_generation) m_generation = std::make_shared<Generation>();
    for (usize i = 0; i < entries->size(); ++i) {
        const auto& parsed_name = selection->parsed[i];
        const auto selected = selection->chosen.find(parsed_name.id);
        if (selected == selection->chosen.end() || selected->second.index != i) continue;
        if (auto loaded = m_generation->LoadEntry(assets, (*entries)[i], parsed_name); !loaded) return loaded;
    }
    return {};
}

bool TexturePack::Resolve(u32 width, u32 height, const u32* native, u32* output) const noexcept try {
    if (!native || !output || !contains(width, height)) return false;
    const auto count = static_cast<usize>(width) * height;
    if (count > kMaxSnapshot / sizeof(u32)) return false;
    const auto digest = core::Fnv1a64(std::as_bytes(std::span(native, count)));
    const auto image = m_generation->Lookup({width, height, digest});
    if (!image) return false;
    std::memcpy(output, image->rgba8.data(), image->rgba8.size());
    // Native zero is transparent. Preserve the source alpha for all other samples.
    for (usize y = 0; y < image->height; ++y) {
        const auto* row = native + y / kScale * width;
        for (usize x = 0; x < image->width; ++x, ++output) {
            const auto pixel = row[x / kScale];
            *output = pixel == 0 ? 0 : (*output & kRgbMask) | (pixel & kAlphaMask);
        }
    }
    return true;
} catch (const std::exception&) {
    return false;
}

} // namespace bof3
