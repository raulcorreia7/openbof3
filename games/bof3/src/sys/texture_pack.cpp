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

struct LayerFile {
    usize index;
    TextureFormat format;
};

struct LayerSelection {
    std::vector<ParsedName> parsed;
    ankerl::unordered_dense::map<TextureID, LayerFile, Hash> chosen;
};

std::expected<LayerSelection, std::string> select_layer_files(std::span<const io::dir_entry> entries, bool png_only) {
    // One chosen file per texture id and layer. Raw beats PNG; any other same-layer alternate is ambiguous.
    LayerSelection out;
    out.parsed.reserve(entries.size());
    out.chosen.reserve(entries.size());
    for (usize i = 0; i < entries.size(); ++i) {
        const auto& entry = entries[i];
        const auto name = parse_name(entry.name);
        if (!name || entry.directory) return std::unexpected("invalid texture name media/render/" + entry.name);
        if (png_only && name->format != TextureFormat::png)
            return std::unexpected("strict PNG texture packs cannot include media/render/" + entry.name);
        out.parsed.push_back(*name);
        const auto [it, inserted] = out.chosen.emplace(name->id, LayerFile{i, name->format});
        if (inserted) continue;
        if (it->second.format == TextureFormat::raw && name->format == TextureFormat::png) continue;
        if (it->second.format == TextureFormat::png && name->format == TextureFormat::raw) {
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
    core::FormatAdapterRegistry codecs;
    ankerl::unordered_dense::map<TextureID, Source, Hash> files;
    ankerl::unordered_dense::set<u64> dimensions;
    usize bytes{};
    std::mutex mutex;
    core::BoundedLRUCache<TextureID, Image, Hash> cache{1024, 64 * 1024 * 1024};

    Generation() { core::register_standard_format_adapters(codecs); }

    Image lookup(const TextureID& id) {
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

    std::expected<void, std::string> load_entry(const io::mount& assets, const io::dir_entry& entry,
                                                const ParsedName& parsed_name) {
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
        std::vector<byte> raw(static_cast<usize>(info->size));
        if (!io::read_exact(**source, 0, raw)) return std::unexpected("cannot read " + path);
        auto image = decode_source(codecs, format, *layout, raw);
        if (!image) return std::unexpected(invalid_texture_message(format, path));

        const auto existing = files.find(id);
        const auto previous_bytes = existing == files.end() ? usize{} : existing->second.bytes.size();
        const auto retained_bytes = bytes - previous_bytes;
        if (raw.size() > max_snapshot - retained_bytes) return std::unexpected("texture packs exceed 1 GiB");
        auto& file = files[id];
        file.bytes = std::move(raw);
        file.format = format;
        bytes = retained_bytes + file.bytes.size();
        dimensions.insert((u64{id.width} << 32u) | id.height);
        cache.put(id, image, image->rgba8.size());
        return {};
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

std::expected<void, std::string> TexturePack::add(const io::mount& assets, bool png_only) {
    auto entries = assets.list("media/render");
    if (!entries) {
        if (entries.error() == io::vfs_error::not_found) return {};
        return std::unexpected("cannot list media/render");
    }
    auto selection = select_layer_files(*entries, png_only);
    if (!selection) return std::unexpected(std::move(selection.error()));

    if (!generation_) generation_ = std::make_shared<Generation>();
    for (usize i = 0; i < entries->size(); ++i) {
        const auto& parsed_name = selection->parsed[i];
        const auto selected = selection->chosen.find(parsed_name.id);
        if (selected == selection->chosen.end() || selected->second.index != i) continue;
        if (auto loaded = generation_->load_entry(assets, (*entries)[i], parsed_name); !loaded) return loaded;
    }
    return {};
}

bool TexturePack::resolve(u32 width, u32 height, const u32* native, u32* output) const noexcept try {
    if (!native || !output || !contains(width, height)) return false;
    const auto count = static_cast<usize>(width) * height;
    if (count > max_snapshot / sizeof(u32)) return false;
    const auto digest = core::fnv1a64(std::as_bytes(std::span(native, count)));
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
