#include <bof3/legacy/retail_adapter.hpp>
#include <content/localization/text.hpp>
#include <content/retail/abilities.hpp>
#include <content/retail/actors.hpp>
#include <content/retail/area.hpp>
#include <content/retail/cells.hpp>
#include <content/retail/emi.hpp>
#include <content/retail/encounters.hpp>
#include <content/retail/messages.hpp>
#include <content/retail/packed_sprite.hpp>
#include <content/retail/records.hpp>
#include <content/retail/script.hpp>
#include <content/retail/sep.hpp>
#include <content/retail/sprite.hpp>
#include <content/retail/texture.hpp>
#include <content/retail/vab.hpp>
#include <content/retail/xa.hpp>

#include <algorithm>
#include <ankerl/unordered_dense.h>
#include <cctype>
#include <cstring>
#include <fstream>
#include <future>
#include <mutex>
#include <sstream>
#include <utility>

namespace bof3::legacy {

namespace {

constexpr u64 kMode2SectorSize = 2352;
constexpr u64 kMode2DataOffset = 24;
constexpr u64 kIsoSectorDataSize = 2048;

[[nodiscard]] u32 read_le32(const byte* p) noexcept {
    return static_cast<u32>(std::to_integer<u8>(p[0])) | (static_cast<u32>(std::to_integer<u8>(p[1])) << 8u) |
           (static_cast<u32>(std::to_integer<u8>(p[2])) << 16u) | (static_cast<u32>(std::to_integer<u8>(p[3])) << 24u);
}

[[nodiscard]] Str to_lower(StrView s) {
    Str out(s);
    for (char& ch : out) {
        ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    }
    return out;
}

[[nodiscard]] bool read_iso_sector(std::ifstream& in, u32 lba, byte out_sector[kIsoSectorDataSize]) {
    const u64 offset = static_cast<u64>(lba) * kMode2SectorSize + kMode2DataOffset;
    in.seekg(static_cast<std::streamoff>(offset), std::ios::beg);
    if (!in) return false;
    in.read(reinterpret_cast<char*>(out_sector), static_cast<std::streamsize>(kIsoSectorDataSize));
    return std::cmp_equal(in.gcount(), kIsoSectorDataSize);
}

void walk_iso_directory(std::ifstream& in, u32 dir_lba, u32 dir_size, const Str& prefix,
                        std::vector<DiscFileEntry>& out) {
    const u32 sector_count =
        static_cast<u32>((static_cast<u64>(dir_size) + kIsoSectorDataSize - 1u) / kIsoSectorDataSize);
    std::vector<byte> buf(static_cast<usize>(sector_count) * kIsoSectorDataSize);
    for (u32 s = 0; s < sector_count; ++s) {
        if (!read_iso_sector(in, dir_lba + s, buf.data() + static_cast<usize>(s) * kIsoSectorDataSize)) {
            return;
        }
    }

    usize pos = 0;
    while (pos < buf.size()) {
        const u8 rec_len = std::to_integer<u8>(buf[pos]);
        if (rec_len == 0) {
            const usize next_sector = ((pos / kIsoSectorDataSize) + 1u) * kIsoSectorDataSize;
            pos = next_sector;
            continue;
        }
        if (pos + rec_len > buf.size() || rec_len < 34) break;

        const u32 extent_lba = read_le32(buf.data() + pos + 2);
        const u32 data_len = read_le32(buf.data() + pos + 10);
        const u8 flags = std::to_integer<u8>(buf[pos + 25]);
        const u8 name_len = std::to_integer<u8>(buf[pos + 32]);
        if (pos + 33u + name_len <= buf.size() && name_len > 0) {
            const u8 first_ch = std::to_integer<u8>(buf[pos + 33]);
            // Skip '.' (0x00) and '..' (0x01)
            if (first_ch != 0x00 && first_ch != 0x01) {
                Str name(reinterpret_cast<const char*>(buf.data() + pos + 33), name_len);
                const usize semi = name.find(';');
                if (semi != Str::npos) name.resize(semi);
                name = to_lower(name);
                Str full = prefix;
                if (!full.empty()) full.push_back('/');
                full += name;
                if ((flags & 0x02u) != 0) {
                    walk_iso_directory(in, extent_lba, data_len, full, out);
                } else {
                    out.push_back(DiscFileEntry{full, extent_lba, data_len});
                }
            }
        }
        pos += rec_len;
    }
}

void spu_synth_render(void* userdata, float* out_interleaved, uint32_t frames, uint32_t channels,
                      uint32_t sample_rate) {
    auto* st = static_cast<SpuSynthState*>(userdata);
    if (!st || !st->clip || !out_interleaved || channels == 0) return;
    const auto& clip = *st->clip;
    if (clip.channels != channels || clip.sample_rate != sample_rate) return;
    const usize available = clip.pcm_interleaved.size() / channels;
    if (st->rendered_frames >= available) return;
    const usize count = std::min<usize>(frames, available - st->rendered_frames);
    const auto* src = clip.pcm_interleaved.data() + st->rendered_frames * channels;
    for (usize i = 0; i < count * channels; ++i) out_interleaved[i] = src[i] * st->gain;
    st->rendered_frames += count;
}

} // namespace

struct DiscCueReader::CacheImpl {
    mutable std::mutex mtx;
    ankerl::unordered_dense::map<Str, usize> path_index;
    engine::core::BoundedLruCache<Str, std::shared_ptr<const std::vector<byte>>> file_lru{128u,
                                                                                          usize{16} * 1024 * 1024};
};

DiscCueReader::DiscCueReader() : cache_(std::make_unique<CacheImpl>()) {}
DiscCueReader::~DiscCueReader() = default;
DiscCueReader::DiscCueReader(DiscCueReader&&) noexcept = default;
DiscCueReader& DiscCueReader::operator=(DiscCueReader&&) noexcept = default;

Expected<void, Str> DiscCueReader::open(StrView cue_path) {
    const std::filesystem::path cue(cue_path);
    std::ifstream cue_in(cue);
    if (!cue_in) {
        return std::unexpected(Str("cannot open cue file: ") + Str(cue_path));
    }

    Str bin_filename;
    Str line;
    while (std::getline(cue_in, line)) {
        const usize file_pos = line.find("FILE");
        if (file_pos == Str::npos) continue;
        const usize q1 = line.find('"', file_pos);
        if (q1 == Str::npos) continue;
        const usize q2 = line.find('"', q1 + 1);
        if (q2 == Str::npos) continue;
        bin_filename = line.substr(q1 + 1, q2 - q1 - 1);
        break;
    }
    if (bin_filename.empty()) {
        return std::unexpected(Str("no Track 1 BINARY FILE entry in cue: ") + Str(cue_path));
    }

    const std::filesystem::path bin = cue.parent_path() / bin_filename;
    std::ifstream bin_in(bin, std::ios::binary);
    if (!bin_in) {
        return std::unexpected(Str("cannot open disc bin file: ") + bin.string());
    }

    byte pvd[kIsoSectorDataSize]{};
    if (!read_iso_sector(bin_in, 16, pvd)) {
        return std::unexpected(Str("failed to read ISO-9660 PVD at sector 16"));
    }
    if (std::to_integer<u8>(pvd[0]) != 0x01 || std::memcmp(pvd + 1, "CD001", 5) != 0) {
        return std::unexpected(Str("invalid ISO-9660 Primary Volume Descriptor"));
    }

    const u32 root_lba = read_le32(pvd + 156 + 2);
    const u32 root_size = read_le32(pvd + 156 + 10);

    std::vector<DiscFileEntry> found;
    walk_iso_directory(bin_in, root_lba, root_size, {}, found);

    bin_path_ = bin;
    entries_ = std::move(found);
    if (!cache_) cache_ = std::make_unique<CacheImpl>();
    {
        std::scoped_lock lock(cache_->mtx);
        cache_->path_index.clear();
        cache_->path_index.reserve(entries_.size());
        for (usize i = 0; i < entries_.size(); ++i) {
            cache_->path_index.emplace(entries_[i].path, i);
        }
        cache_->file_lru.clear();
    }
    return {};
}

std::vector<DiscFileEntry> DiscCueReader::list_files(StrView suffix_filter) const {
    if (suffix_filter.empty()) return entries_;
    const Str lower_suffix = to_lower(suffix_filter);
    std::vector<DiscFileEntry> out;
    for (const auto& e : entries_) {
        if (e.path.ends_with(lower_suffix)) {
            out.push_back(e);
        }
    }
    return out;
}

Opt<DiscFileEntry> DiscCueReader::find_file(StrView normalized_path) const {
    const Str key = to_lower(normalized_path);
    if (cache_) {
        std::scoped_lock lock(cache_->mtx);
        if (const auto it = cache_->path_index.find(key); it != cache_->path_index.end()) {
            return entries_[it->second];
        }
        return std::nullopt;
    }
    for (const auto& e : entries_) {
        if (e.path == key) return e;
    }
    return std::nullopt;
}

Expected<std::vector<byte>, Str> DiscCueReader::read_file(StrView normalized_path) const {
    if (!is_open()) return std::unexpected(Str("disc reader is not open"));
    const Str key = to_lower(normalized_path);
    if (cache_) {
        std::scoped_lock lock(cache_->mtx);
        if (auto* hit = cache_->file_lru.find(key); hit != nullptr && *hit != nullptr) {
            return **hit;
        }
    }

    const auto entry = find_file(key);
    if (!entry) return std::unexpected(Str("disc file not found: ") + Str(normalized_path));

    std::ifstream in(bin_path_, std::ios::binary);
    if (!in) return std::unexpected(Str("failed to open disc bin for read"));

    std::vector<byte> data(entry->size);
    u32 remaining = entry->size;
    u32 sector = entry->lba;
    usize dst_off = 0;
    byte tmp[kIsoSectorDataSize]{};
    while (remaining > 0) {
        if (!read_iso_sector(in, sector, tmp)) {
            return std::unexpected(Str("failed to read disc sector"));
        }
        const u32 chunk = std::min<u32>(remaining, static_cast<u32>(kIsoSectorDataSize));
        std::memcpy(data.data() + dst_off, tmp, chunk);
        dst_off += chunk;
        remaining -= chunk;
        ++sector;
    }

    if (cache_) {
        auto shared = std::make_shared<const std::vector<byte>>(data);
        const usize cost = shared->size();
        std::scoped_lock lock(cache_->mtx);
        (void)cache_->file_lru.put(key, std::move(shared), cost);
    }
    return data;
}

void DiscCueReader::read_file_async(StrView normalized_path, engine::core::JobSystem& jobs,
                                    std::function<void(Expected<std::vector<byte>, Str>)> on_done) const {
    Str path_copy(normalized_path);
    jobs.submit_async(
        [this, path_copy = std::move(path_copy), cb = std::move(on_done)](u32) { cb(read_file(path_copy)); });
}

void DiscCueReader::prefetch_files(Span<const StrView> normalized_paths, engine::core::JobSystem& jobs,
                                   bool enabled) const {
    if (!enabled || !is_open() || normalized_paths.empty()) return;
    for (const StrView p : normalized_paths) {
        if (p.empty()) continue;
        Str key = to_lower(p);
        if (cache_) {
            std::scoped_lock lock(cache_->mtx);
            if (cache_->file_lru.contains(key)) continue;
        }
        jobs.submit_async([this, key = std::move(key)](u32) {
            if (const auto prefetched = read_file(key); !prefetched) {
            }
        });
    }
}

void DiscCueReader::set_cache_budget(usize max_entries, usize max_bytes) const {
    if (!cache_) return;
    std::scoped_lock lock(cache_->mtx);
    cache_->file_lru.set_budget(max_entries, max_bytes);
}

engine::core::LruCacheStats DiscCueReader::cache_stats() const {
    if (!cache_) return {};
    std::scoped_lock lock(cache_->mtx);
    return cache_->file_lru.stats();
}

void DiscCueReader::clear_cache() const {
    if (!cache_) return;
    std::scoped_lock lock(cache_->mtx);
    cache_->file_lru.clear();
}

void register_retail_format_adapters(engine::core::FormatAdapterRegistry& registry) {
    using namespace engine::core;

    registry.register_adapter(kFormatBof3Emi, [](ByteSpan raw) -> Expected<AssetPayload, AssetError> {
        try {
            AssetPayload out{};
            out.format = kFormatBof3Emi;
            out.custom = std::make_shared<content::retail::EmiArchive>(content::retail::parse_emi(raw));
            return out;
        } catch (const std::exception&) {
            return std::unexpected(AssetError::DecodeFailed);
        }
    });

    registry.register_adapter(kFormatBof3AreaMap, [](ByteSpan raw) -> Expected<AssetPayload, AssetError> {
        try {
            AssetPayload out{};
            out.format = kFormatBof3AreaMap;
            out.custom = std::make_shared<content::retail::AreaMap>(content::retail::parse_area(raw));
            return out;
        } catch (const std::exception&) {
            return std::unexpected(AssetError::DecodeFailed);
        }
    });

    registry.register_adapter(kFormatBof3Cells, [](ByteSpan raw) -> Expected<AssetPayload, AssetError> {
        try {
            AssetPayload out{};
            out.format = kFormatBof3Cells;
            out.custom = std::make_shared<content::retail::CellGrid>(content::retail::parse_cells(raw));
            return out;
        } catch (const std::exception&) {
            return std::unexpected(AssetError::DecodeFailed);
        }
    });

    registry.register_adapter(kFormatBof3Texture, [](ByteSpan raw) -> Expected<AssetPayload, AssetError> {
        try {
            AssetPayload out{};
            out.format = kFormatBof3Texture;
            out.custom = std::make_shared<content::retail::TimImage>(content::retail::decode_tim(raw));
            return out;
        } catch (const std::exception&) {
            return std::unexpected(AssetError::DecodeFailed);
        }
    });

    registry.register_adapter(kFormatBof3Sprite, [](ByteSpan raw) -> Expected<AssetPayload, AssetError> {
        if (raw.empty()) return std::unexpected(AssetError::DecodeFailed);
        try {
            AssetPayload out{};
            out.format = kFormatBof3Sprite;
            out.custom = std::make_shared<content::retail::SpriteData>(content::retail::parse_sprite(raw));
            return out;
        } catch (const std::exception& ignored) {
            // Fall through to LZ77-packed party sprite container decoder.
            (void)ignored;
        }
        try {
            AssetPayload out{};
            out.format = kFormatBof3Sprite;
            out.custom = std::make_shared<content::retail::PackedSprite>(content::retail::parse_packed_sprite(raw));
            return out;
        } catch (const std::exception&) {
            return std::unexpected(AssetError::DecodeFailed);
        }
    });

    registry.register_adapter(kFormatBof3Table, [](ByteSpan raw) -> Expected<AssetPayload, AssetError> {
        if (raw.empty()) return std::unexpected(AssetError::DecodeFailed);
        try {
            AssetPayload out{};
            out.format = kFormatBof3Table;
            out.custom = std::make_shared<content::retail::AbilityTable>(content::retail::parse_abilities(raw));
            return out;
        } catch (const std::exception& ignored) {
            // Try remaining retail table layouts (shops, encounters, area actors).
            (void)ignored;
        }
        try {
            AssetPayload out{};
            out.format = kFormatBof3Table;
            out.custom = std::make_shared<content::retail::ShopTable>(content::retail::parse_shops(raw));
            return out;
        } catch (const std::exception& ignored) {
            // Not a shop table payload; try area encounter block next.
            (void)ignored;
        }
        try {
            AssetPayload out{};
            out.format = kFormatBof3Table;
            out.custom = std::make_shared<content::retail::EncounterBlock>(content::retail::parse_encounters(raw));
            return out;
        } catch (const std::exception& ignored) {
            // Not an encounter block; try area actor table next.
            (void)ignored;
        }
        try {
            AssetPayload out{};
            out.format = kFormatBof3Table;
            out.custom = std::make_shared<content::retail::ActorTable>(content::retail::parse_actors(raw));
            return out;
        } catch (const std::exception&) {
            return std::unexpected(AssetError::DecodeFailed);
        }
    });

    registry.register_adapter(kFormatBof3Text, [](ByteSpan raw) -> Expected<AssetPayload, AssetError> {
        if (raw.empty()) return std::unexpected(AssetError::DecodeFailed);
        try {
            AssetPayload out{};
            out.format = kFormatBof3Text;
            out.custom = std::make_shared<content::retail::MessageTable>(content::retail::parse_messages(raw));
            return out;
        } catch (const std::exception& ignored) {
            // Fall through to standalone retail text string decoding.
            (void)ignored;
        }
        try {
            AssetPayload out{};
            out.format = kFormatBof3Text;
            out.custom = std::make_shared<content::localization::GameText>(
                content::localization::decode_text(content::localization::TextEncoding::message, raw));
            return out;
        } catch (const std::exception&) {
            return std::unexpected(AssetError::DecodeFailed);
        }
    });

    registry.register_adapter(kFormatBof3Script, [](ByteSpan raw) -> Expected<AssetPayload, AssetError> {
        try {
            AssetPayload out{};
            out.format = kFormatBof3Script;
            out.custom = std::make_shared<content::retail::ScriptTable>(content::retail::parse_script(raw));
            return out;
        } catch (const std::exception&) {
            return std::unexpected(AssetError::DecodeFailed);
        }
    });

    registry.register_adapter(kFormatBof3Vab, [](ByteSpan raw) -> Expected<AssetPayload, AssetError> {
        try {
            AssetPayload out{};
            out.format = kFormatBof3Vab;
            out.custom = std::make_shared<content::retail::VabHeader>(content::retail::parse_vab_header(raw));
            return out;
        } catch (const std::exception&) {
            return std::unexpected(AssetError::DecodeFailed);
        }
    });

    registry.register_adapter(kFormatBof3Sep, [](ByteSpan raw) -> Expected<AssetPayload, AssetError> {
        try {
            AssetPayload out{};
            out.format = kFormatBof3Sep;
            out.custom = std::make_shared<content::retail::SequencePackage>(content::retail::parse_sep(raw));
            return out;
        } catch (const std::exception&) {
            return std::unexpected(AssetError::DecodeFailed);
        }
    });

    registry.register_adapter(kFormatBof3Xa, [](ByteSpan raw) -> Expected<AssetPayload, AssetError> {
        try {
            AssetPayload out{};
            out.format = kFormatBof3Xa;
            out.custom = std::make_shared<content::retail::XaSector>(content::retail::parse_xa(raw));
            return out;
        } catch (const std::exception&) {
            return std::unexpected(AssetError::DecodeFailed);
        }
    });
}

Expected<CookedAreaSummary, Str> stream_and_cook_area_async(const DiscCueReader& disc, StrView emi_path,
                                                            engine::core::JobSystem& jobs, StrView cache_dir) {
    // Check disk cache first if configured
    std::filesystem::path cache_file;
    if (!cache_dir.empty()) {
        Str safe_name(emi_path);
        for (char& ch : safe_name) {
            if (ch == '/' || ch == '\\') ch = '_';
        }
        cache_file = std::filesystem::path(cache_dir) / (safe_name + ".summary");
        if (std::filesystem::exists(cache_file)) {
            std::ifstream in(cache_file);
            CookedAreaSummary cached{};
            cached.emi_path = Str(emi_path);
            cached.from_disk_cache = true;
            u32 has_map = 0;
            if (in >> cached.emi_entry_count >> cached.map_width >> cached.map_height >> cached.tile_count >>
                cached.cell_count >> has_map) {
                cached.has_area_map = (has_map != 0);
                return cached;
            }
        }
    }

    std::promise<Expected<std::vector<byte>, Str>> prom;
    auto fut = prom.get_future();
    disc.read_file_async(emi_path, jobs, [&](Expected<std::vector<byte>, Str> res) { prom.set_value(std::move(res)); });

    auto raw_emi = fut.get();
    if (!raw_emi) return std::unexpected(raw_emi.error());

    CookedAreaSummary summary{};
    summary.emi_path = Str(emi_path);
    try {
        const auto archive = content::retail::parse_emi(*raw_emi);
        summary.emi_entry_count = archive.entries.size();
        for (const auto& entry : archive.entries) {
            if (entry.payload.size() < 64) continue;
            try {
                const auto map = content::retail::parse_area(entry.payload);
                const auto& layout = map.layout();
                summary.map_width = layout.width;
                summary.map_height = layout.height;
                summary.tile_count = layout.tiles.size();
                summary.cell_count = layout.cells.size();
                summary.has_area_map = true;
                break;
            } catch (const std::exception& ignored) {
                // Non-area entry (texture/script/etc.); continue scanning EMI entries.
                (void)ignored;
            }
        }
    } catch (const std::exception& e) {
        return std::unexpected(Str("parse_emi failed: ") + e.what());
    }

    if (!cache_file.empty()) {
        std::filesystem::create_directories(cache_file.parent_path());
        std::ofstream out(cache_file);
        out << summary.emi_entry_count << ' ' << summary.map_width << ' ' << summary.map_height << ' '
            << summary.tile_count << ' ' << summary.cell_count << ' ' << (summary.has_area_map ? 1u : 0u) << '\n';
    }
    return summary;
}

AudioSynthNode make_spu_synth_node(SpuSynthState* state) noexcept {
    AudioSynthNode node{};
    node.abi_version = ENGINE_AUDIO_SYNTH_ABI_VERSION;
    node.struct_size = static_cast<u32>(sizeof(AudioSynthNode));
    node.node_id = "bof3.spu_synth";
    node.userdata = state;
    node.render_fn = &spu_synth_render;
    return node;
}

} // namespace bof3::legacy
