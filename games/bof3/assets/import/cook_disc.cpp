#include <bof3/assets/import/disc_mount.hpp>
#include <bof3/assets/schema/cooked_content.hpp>
#include <engine/core/bytes.hpp>
#include <engine/core/fs/source_mount.hpp>
#include <engine/core/raii/scope_exit.hpp>
#include <engine/core/sha256.hpp>
#include <engine/sim/luau_host.hpp>

#include "area_sprites.hpp"
#include "catalog.hpp"

#include <algorithm>
#include <ankerl/unordered_dense.h>
#include <atomic>
#include <cmath>
#include <exception>
#include <filesystem>
#include <format>
#include <fstream>
#include <iterator>
#include <limits>
#include <memory>
#include <mutex>
#include <numeric>
#include <stdexcept>
#include <thread>
#include <zlib.h>

namespace bof3::assets::import {

struct ResolvedMediaIds {
    std::vector<u32> score_media_ids;
    std::vector<u32> battle_media_ids;
    std::vector<u32> xa_media_ids;
};

ResolvedMediaIds ResolveMediaCatalogIds(const DiscSource& disc, Span<const Str> scores,
                                        Span<const Str> battle_packages);

namespace {

constexpr u32 kCookFormatVersion = 1u;
constexpr u16 kZipMethodStored = 0u;
constexpr u16 kZipMethodDeflate = 8u;
constexpr u16 kZipVersionMadeByUnix = (3u << 8u) | 20u;
constexpr u16 kZipVersionNeeded = 20u;
constexpr u16 kZipDosTime1980 = 0x0000u;
constexpr u16 kZipDosDate1980 = 0x0021u; // 1980-01-01
constexpr u32 kZipExternalAttrRegularFile = 0100644u << 16u;
constexpr u32 kZipSigLocalHeader = 0x04034b50u;
constexpr u32 kZipSigCentralHeader = 0x02014b50u;
constexpr u32 kZipSigEocd = 0x06054b50u;
constexpr u64 kMaxCompressionRatio = 900u;
constexpr usize kMaxZipEntries = 0xffffu;
constexpr u64 kMaxZip32Bytes = std::numeric_limits<u32>::max();
constexpr int kDeflateLevel = 6;
constexpr int kDeflateMemLevel = 8;
constexpr u32 kZipLocalHeaderBytes = 30u;
constexpr u32 kZipCentralHeaderBytes = 46u;
constexpr u32 kZipEocdBytes = 22u;
constexpr u32 kWavChunkHeaderBytes = 8u;
constexpr u32 kWavFmtChunkBytes = 16u;
constexpr u16 kWavPcmFormatTag = 1u;
constexpr u16 kWavBitsPerSample = 16u;
constexpr u32 kWavRiffHeaderPayloadBytes = 36u;
constexpr f32 kPcm16Scale = 32767.0f;
constexpr u8 kJsonCtrlLimit = 0x20u;
constexpr StrView kPackId = "bof3.cooked";
constexpr StrView kPackVersion = "1.0.0";
constexpr StrView kPackRequiresSdk = "1.0.0";
constexpr StrView kPackType = "base";
constexpr StrView kPackTitle = "Cooked BOF3 Pack";
constexpr StrView kPackTomlPath = "pack.toml";
constexpr StrView kManifestPath = "cook_manifest.json";

struct PendingZipItem {
    Str path;
    Str kind;
    std::vector<byte> raw;
    Str meta_json = "{}";
};

struct CookedZipItem {
    Str path;
    Str kind;
    Str meta_json = "{}";
    std::vector<byte> payload;
    Str sha256;
    u32 raw_size = 0u;
    u32 crc32 = 0u;
    u16 method = kZipMethodStored;
    u32 local_offset = 0u;
};

io::Vfs OverlayFiles(Span<const Str> paths) {
    io::Vfs files;
    for (const auto& path : paths) {
        auto layer = platform::MakeSourceMount(path);
        if (!layer) throw std::runtime_error("cannot mount " + path);
        const auto root = (*layer)->Stat("emi");
        if (!root || !root->directory) throw std::runtime_error("expected emi/ in " + path);
        files.Add(std::move(*layer));
    }
    return files;
}

std::vector<DiscFileEntry> ListSortedAreaFiles(const CatalogSource& disc) {
    auto files = disc.ListFiles(".emi");
    std::erase_if(files, [](const DiscFileEntry& f) {
        return !std::filesystem::path(f.path).filename().string().starts_with("area");
    });
    std::ranges::sort(files, {}, &DiscFileEntry::path);
    return files;
}

std::vector<Enemy> BuildEnemyCatalog(Span<const FieldMap> areas) {
    ankerl::unordered_dense::set<u32> seen;
    std::vector<Enemy> catalog;
    for (const FieldMap& area : areas) {
        for (const Enemy& unit : area.units) {
            if (seen.insert(unit.id).second) catalog.push_back(unit);
        }
    }
    std::ranges::sort(catalog, {}, &Enemy::id);
    return catalog;
}

std::vector<byte> EncodeWav16Pcm(const core::AudioClip& clip) {
    if (clip.channels == 0u || clip.sample_rate == 0u || clip.pcm_interleaved.empty()) return {};
    const u64 sample_count = clip.pcm_interleaved.size();
    const u64 data_bytes = sample_count * sizeof(i16);
    if (data_bytes > kMaxZip32Bytes - kWavRiffHeaderPayloadBytes - kWavChunkHeaderBytes) {
        throw std::runtime_error("WAV clip exceeds 32-bit RIFF limit");
    }
    const u32 byte_rate = clip.sample_rate * clip.channels * static_cast<u32>(sizeof(i16));
    const u16 block_align = static_cast<u16>(clip.channels * sizeof(i16));
    std::vector<byte> out;
    out.reserve(static_cast<usize>(kWavRiffHeaderPayloadBytes + kWavChunkHeaderBytes + data_bytes));
    const auto push_tag = [&](StrView tag) {
        const auto* raw = reinterpret_cast<const byte*>(tag.data());
        out.insert(out.end(), raw, raw + tag.size());
    };
    push_tag("RIFF");
    core::AppendLe<u32>(out, static_cast<u32>(kWavRiffHeaderPayloadBytes + data_bytes));
    push_tag("WAVE");
    push_tag("fmt ");
    core::AppendLe<u32>(out, kWavFmtChunkBytes);
    core::AppendLe<u16>(out, kWavPcmFormatTag);
    core::AppendLe<u16>(out, static_cast<u16>(clip.channels));
    core::AppendLe<u32>(out, clip.sample_rate);
    core::AppendLe<u32>(out, byte_rate);
    core::AppendLe<u16>(out, block_align);
    core::AppendLe<u16>(out, kWavBitsPerSample);
    push_tag("data");
    core::AppendLe<u32>(out, static_cast<u32>(data_bytes));
    const usize header_bytes = out.size();
    out.resize(header_bytes + static_cast<usize>(data_bytes));
    byte* dst = out.data() + header_bytes;
    for (const f32 sample : clip.pcm_interleaved) {
        const f32 clamped = std::isfinite(sample) ? std::clamp(sample, -1.0f, 1.0f) : 0.0f;
        const i16 quantized = static_cast<i16>(std::lround(clamped * kPcm16Scale));
        core::StoreLe<u16>(dst, static_cast<u16>(quantized));
        dst += sizeof(i16);
    }
    return out;
}

u32 Crc32Bytes(ByteSpan raw) noexcept {
    if (raw.empty()) return 0u;
    const uLong crc = ::crc32_z(0uL, reinterpret_cast<const Bytef*>(raw.data()), raw.size());
    return static_cast<u32>(crc);
}

std::vector<byte> RawDeflate(ByteSpan raw) {
    z_stream stream{};
    if (deflateInit2(&stream, kDeflateLevel, Z_DEFLATED, -MAX_WBITS, kDeflateMemLevel, Z_DEFAULT_STRATEGY) != Z_OK) {
        throw std::runtime_error("zlib deflateInit2 failed");
    }
    const auto zs_guard = core::raii::MakeScopeExit([&stream]() noexcept { deflateEnd(&stream); });

    const uLong bound = deflateBound(&stream, static_cast<uLong>(raw.size()));
    std::vector<byte> out(static_cast<usize>(bound));
    stream.next_in = const_cast<Bytef*>(reinterpret_cast<const Bytef*>(raw.data()));
    stream.avail_in = static_cast<uInt>(raw.size());
    stream.next_out = reinterpret_cast<Bytef*>(out.data());
    stream.avail_out = static_cast<uInt>(out.size());
    if (deflate(&stream, Z_FINISH) != Z_STREAM_END) throw std::runtime_error("zlib deflate failed");
    out.resize(static_cast<usize>(stream.total_out));
    return out;
}

CookedZipItem MakeZipItem(Str path, Str kind, std::vector<byte> raw, Str meta_json = "{}") {
    if (raw.size() > kMaxZip32Bytes) throw std::runtime_error("cooked entry exceeds 32-bit ZIP limit: " + path);
    CookedZipItem item{};
    item.path = std::move(path);
    item.kind = std::move(kind);
    item.meta_json = std::move(meta_json);
    item.sha256 = core::Sha256Hex(ByteSpan{raw});
    item.raw_size = static_cast<u32>(raw.size());
    item.crc32 = Crc32Bytes(ByteSpan{raw});
    item.method = kZipMethodStored;
    if (!raw.empty()) {
        std::vector<byte> deflated = RawDeflate(raw);
        const bool smaller = deflated.size() < raw.size();
        const bool ratio_safe = !deflated.empty() && ((raw.size() - 1u) / deflated.size()) < kMaxCompressionRatio;
        if (smaller && ratio_safe) {
            item.method = kZipMethodDeflate;
            item.payload = std::move(deflated);
        }
    }
    if (item.method == kZipMethodStored) item.payload = std::move(raw);
    return item;
}

std::vector<CookedZipItem> CookZipItemsParallel(std::vector<PendingZipItem> pending) {
    if (pending.empty()) return {};
    std::vector<CookedZipItem> entries(pending.size());
    std::vector<usize> order(pending.size());
    std::iota(order.begin(), order.end(), 0u);
    // Schedule largest entries first so multi-megabyte shards do not form a tail straggler.
    std::ranges::sort(order, [&](usize a, usize b) { return pending[a].raw.size() > pending[b].raw.size(); });

    constexpr usize kMaxCookWorkers = 16u;
    const usize hw = std::clamp(static_cast<usize>(std::thread::hardware_concurrency()), usize{1u}, kMaxCookWorkers);
    const usize worker_count = std::min(pending.size(), hw);
    std::atomic<usize> next_pos{0u};
    std::atomic<bool> failed{false};
    std::mutex error_mutex;
    std::exception_ptr first_error;

    auto run_worker = [&]() {
        while (!failed.load(std::memory_order_relaxed)) {
            const usize pos = next_pos.fetch_add(1u, std::memory_order_relaxed);
            if (pos >= order.size()) break;
            const usize idx = order[pos];
            try {
                PendingZipItem& src = pending[idx];
                entries[idx] =
                    MakeZipItem(std::move(src.path), std::move(src.kind), std::move(src.raw), std::move(src.meta_json));
            } catch (...) {
                std::scoped_lock lock(error_mutex);
                if (!first_error) first_error = std::current_exception();
                failed.store(true, std::memory_order_relaxed);
                return;
            }
        }
    };

    if (worker_count > 1u) {
        std::vector<std::jthread> workers;
        workers.reserve(worker_count - 1u);
        for (usize w = 1u; w < worker_count; ++w) {
            workers.emplace_back(run_worker);
        }
        run_worker();
    } else {
        run_worker();
    }
    if (first_error) std::rethrow_exception(first_error);
    return entries;
}

std::vector<byte> StringBytes(StrView text) {
    const auto* raw = reinterpret_cast<const byte*>(text.data());
    return {raw, raw + text.size()};
}

Str JsonEscape(StrView text) {
    Str out;
    out.reserve(text.size() + 2u);
    for (const char ch : text) {
        const auto u = static_cast<u8>(ch);
        if (ch == '"' || ch == '\\') {
            out.push_back('\\');
            out.push_back(ch);
        } else if (u < kJsonCtrlLimit) {
            out += std::format("\\u{:04x}", u);
        } else {
            out.push_back(ch);
        }
    }
    return out;
}

Str BuildPackToml() {
    return std::format("[pack]\nid = \"{}\"\nversion = \"{}\"\nrequires_sdk = \"{}\"\ntype = \"{}\"\ntitle = \"{}\"\n",
                       kPackId, kPackVersion, kPackRequiresSdk, kPackType, kPackTitle);
}

Str BuildPrototypeCountsJson(const sim::PrototypeDb& db) {
    auto cats = db.Categories();
    std::ranges::sort(cats);
    Str out = "{";
    for (usize i = 0u; i < cats.size(); ++i) {
        if (i != 0u) out += ',';
        out += std::format("\"{}\":{}", JsonEscape(cats[i]), db.Count(cats[i]));
    }
    out += '}';
    return out;
}

Str ComputePackDigest(Span<const CookedZipItem> sorted_entries) {
    core::SHA256Hasher hasher;
    for (const CookedZipItem& entry : sorted_entries) {
        const Str line = entry.path + ":" + entry.sha256 + "\n";
        hasher.Update(line);
    }
    return hasher.FinalizeHex();
}

Str BuildCookManifestJson(Span<const CookedZipItem> sorted_entries, const sim::PrototypeDb& db) {
    const Str pack_sha256 = ComputePackDigest(sorted_entries);
    Str out = R"({"cooker":"openbof_cook","entries":[)";
    for (usize i = 0u; i < sorted_entries.size(); ++i) {
        const CookedZipItem& e = sorted_entries[i];
        if (i != 0u) out += ',';
        const StrView comp = e.method == kZipMethodDeflate ? "deflate" : "store";
        out += std::format(R"({{"compression":"{}","kind":"{}","meta":{},"path":"{}","sha256":"{}","size":{}}})", comp,
                           JsonEscape(e.kind), e.meta_json, JsonEscape(e.path), e.sha256, e.raw_size);
    }
    out += std::format(
        R"(],"format_version":{},"pack":{{"conflicts":[],"dependencies":{{}},"id":"{}","load_after":[],"replaces":[],"requires_sdk":"{}","type":"{}","version":"{}"}},"pack_sha256":"{}","prototype_counts":{}}})"
        "\n",
        kCookFormatVersion, kPackId, kPackRequiresSdk, kPackType, kPackVersion, pack_sha256,
        BuildPrototypeCountsJson(db));
    return out;
}

void WriteBytes(std::ofstream& stream, ByteSpan data) {
    if (data.empty()) return;
    stream.write(reinterpret_cast<const char*>(data.data()), static_cast<std::streamsize>(data.size()));
}

void WriteZipLocalHeader(std::ofstream& stream, const CookedZipItem& item) {
    std::vector<byte> hdr;
    hdr.reserve(kZipLocalHeaderBytes + item.path.size());
    core::AppendLe<u32>(hdr, kZipSigLocalHeader);
    core::AppendLe<u16>(hdr, kZipVersionNeeded);
    core::AppendLe<u16>(hdr, 0u);
    core::AppendLe<u16>(hdr, item.method);
    core::AppendLe<u16>(hdr, kZipDosTime1980);
    core::AppendLe<u16>(hdr, kZipDosDate1980);
    core::AppendLe<u32>(hdr, item.crc32);
    core::AppendLe<u32>(hdr, static_cast<u32>(item.payload.size()));
    core::AppendLe<u32>(hdr, item.raw_size);
    core::AppendLe<u16>(hdr, static_cast<u16>(item.path.size()));
    core::AppendLe<u16>(hdr, 0u);
    const auto* name = reinterpret_cast<const byte*>(item.path.data());
    hdr.insert(hdr.end(), name, name + item.path.size());
    WriteBytes(stream, hdr);
    WriteBytes(stream, item.payload);
}

void WriteZipCentralHeader(std::ofstream& stream, const CookedZipItem& item) {
    std::vector<byte> hdr;
    hdr.reserve(kZipCentralHeaderBytes + item.path.size());
    core::AppendLe<u32>(hdr, kZipSigCentralHeader);
    core::AppendLe<u16>(hdr, kZipVersionMadeByUnix);
    core::AppendLe<u16>(hdr, kZipVersionNeeded);
    core::AppendLe<u16>(hdr, 0u);
    core::AppendLe<u16>(hdr, item.method);
    core::AppendLe<u16>(hdr, kZipDosTime1980);
    core::AppendLe<u16>(hdr, kZipDosDate1980);
    core::AppendLe<u32>(hdr, item.crc32);
    core::AppendLe<u32>(hdr, static_cast<u32>(item.payload.size()));
    core::AppendLe<u32>(hdr, item.raw_size);
    core::AppendLe<u16>(hdr, static_cast<u16>(item.path.size()));
    core::AppendLe<u16>(hdr, 0u);
    core::AppendLe<u16>(hdr, 0u);
    core::AppendLe<u16>(hdr, 0u);
    core::AppendLe<u16>(hdr, 0u);
    core::AppendLe<u32>(hdr, kZipExternalAttrRegularFile);
    core::AppendLe<u32>(hdr, item.local_offset);
    const auto* name = reinterpret_cast<const byte*>(item.path.data());
    hdr.insert(hdr.end(), name, name + item.path.size());
    WriteBytes(stream, hdr);
}

void WriteZipEndRecord(std::ofstream& stream, u16 entry_count, u32 cd_size, u32 cd_offset) {
    std::vector<byte> eocd;
    eocd.reserve(kZipEocdBytes);
    core::AppendLe<u32>(eocd, kZipSigEocd);
    core::AppendLe<u16>(eocd, 0u);
    core::AppendLe<u16>(eocd, 0u);
    core::AppendLe<u16>(eocd, entry_count);
    core::AppendLe<u16>(eocd, entry_count);
    core::AppendLe<u32>(eocd, cd_size);
    core::AppendLe<u32>(eocd, cd_offset);
    core::AppendLe<u16>(eocd, 0u);
    WriteBytes(stream, eocd);
}

void WriteDeterministicZipAtomic(std::vector<CookedZipItem>& all_items, const std::filesystem::path& output_path) {
    if (all_items.size() > kMaxZipEntries) throw std::runtime_error("too many entries for ZIP32 archive");
    std::ranges::sort(all_items, {}, &CookedZipItem::path);
    if (!output_path.parent_path().empty()) std::filesystem::create_directories(output_path.parent_path());

    const std::filesystem::path temp_path = output_path.string() + ".tmp." + std::to_string(all_items.size());
    std::error_code ec;
    try {
        std::ofstream stream(temp_path, std::ios::binary | std::ios::trunc);
        if (!stream) throw std::runtime_error("cannot open temp archive for writing");
        u64 offset = 0u;
        for (CookedZipItem& item : all_items) {
            if (offset > kMaxZip32Bytes) throw std::runtime_error("archive exceeds 32-bit ZIP limit");
            item.local_offset = static_cast<u32>(offset);
            WriteZipLocalHeader(stream, item);
            offset += kZipLocalHeaderBytes + item.path.size() + item.payload.size();
        }
        const u64 cd_start = offset;
        for (const CookedZipItem& item : all_items) WriteZipCentralHeader(stream, item);
        const u64 cd_end = static_cast<u64>(stream.tellp());
        if (cd_start > kMaxZip32Bytes || cd_end - cd_start > kMaxZip32Bytes) {
            throw std::runtime_error("central directory exceeds 32-bit ZIP limit");
        }
        WriteZipEndRecord(stream, static_cast<u16>(all_items.size()), static_cast<u32>(cd_end - cd_start),
                          static_cast<u32>(cd_start));
        stream.flush();
        if (!stream.good()) throw std::runtime_error("failed flushing temp archive");
        stream.close();
        std::filesystem::rename(temp_path, output_path, ec);
        if (ec) throw std::runtime_error("atomic rename failed: " + ec.message());
    } catch (...) {
        std::filesystem::remove(temp_path, ec);
        throw;
    }
}

void AppendAudioEntries(const char* source, std::vector<PendingZipItem>& entries) {
    std::vector<core::AudioClip> clips;
    Str audio_err;
    if (!engine_load_audio(source, &clips, &audio_err)) throw std::runtime_error(audio_err);
    for (usize i = 0u; i < clips.size(); ++i) {
        std::vector<byte> wav = EncodeWav16Pcm(clips[i]);
        if (wav.empty()) continue;
        const u64 data_bytes = clips[i].pcm_interleaved.size() * sizeof(i16);
        Str path = i == 0u ? Str{"assets/audio/startup.wav"} : std::format("assets/audio/sfx/{:04}.wav", i);
        Str meta = std::format("{{\"audio_format\":\"pcm\",\"bits_per_sample\":{},\"channels\":{},\"data_bytes\":{},"
                               "\"sample_rate\":{}}}",
                               kWavBitsPerSample, clips[i].channels, data_bytes, clips[i].sample_rate);
        entries.push_back({std::move(path), "audio", std::move(wav), std::move(meta)});
    }
}

std::vector<byte> EncodePartyAnimChunk(Span<const BattleAnimation> anims) {
    if (!anims.empty()) {
        const auto shards = EncodeBattleAnimationShards(anims, static_cast<u32>(anims.size()));
        if (!shards.empty()) return shards.front();
    }
    std::vector<byte> empty;
    core::AppendLe<u32>(empty, static_cast<u32>(anims.size()));
    core::AppendLe<u32>(empty, 0u);
    return empty;
}

void AppendCookedContentEntries(const GameContent& content, std::vector<PendingZipItem>& entries) {
    auto enemy_shards = EncodeBattleAnimationShards(content.enemy_animations, kCookedEnemyAnimShardSize);
    const CookedContentHeader hdr{
        GameContent::kSchema,
        static_cast<u32>(content.areas.size()),
        static_cast<u32>(enemy_shards.size()),
    };
    entries.push_back({Str{kCookedHeaderPath}, "asset", EncodeCookedHeader(hdr), "{}"});
    entries.push_back({Str{kCookedCatalogPath}, "asset", EncodeCookedCatalog(content), "{}"});
    entries.push_back({Str{kCookedSpritesPath}, "asset", EncodeRenderImageTable(content.sprites, false), "{}"});
    entries.push_back({Str{kCookedArtPath}, "asset", EncodeRenderImageTable(content.art, false), "{}"});
    entries.push_back({Str{kCookedEnemiesPath}, "asset", EncodeRenderImageTable(content.enemies, true), "{}"});
    entries.push_back({Str{kCookedPartyAnimPath}, "asset", EncodePartyAnimChunk(content.party_animations), "{}"});
    for (u32 s = 0u; s < static_cast<u32>(enemy_shards.size()); ++s) {
        entries.push_back({CookedEnemyAnimShardPath(s), "asset", std::move(enemy_shards[s]), "{}"});
    }
    for (u32 i = 0u; i < static_cast<u32>(content.areas.size()); ++i) {
        entries.push_back({CookedAreaPath(i), "asset", EncodeFieldMap(content.areas[i]), "{}"});
    }
}

GameContent LoadFullContent(const DiscSource& raw_disc, const CatalogSource& disc) {
    GameContent content{};
    content.areas = LoadAreas(disc);
    const auto area_files = ListSortedAreaFiles(disc);
    content.area_manifest.reserve(std::min(area_files.size(), content.areas.size()));
    for (usize i = 0u; i < content.areas.size() && i < area_files.size(); ++i) {
        content.area_manifest.push_back({content.areas[i].area_id, area_files[i].path, static_cast<u32>(i)});
    }
    content.items = LoadItems(disc);
    content.art = LoadArtCatalog(disc);
    content.abilities = LoadAbilities(disc);
    content.stores = LoadStores(disc);
    LowerPartyCatalog(disc, content.Catalog());
    LoadBattleParty(disc, content);
    LoadEnemyArt(disc, content);
    content.enemy_catalog = BuildEnemyCatalog(content.areas);
    LoadScores(disc, content);
    auto media = ResolveMediaCatalogIds(raw_disc, content.scores, content.battle_packages);
    content.score_media_ids = std::move(media.score_media_ids);
    content.battle_media_ids = std::move(media.battle_media_ids);
    content.xa_media_ids = std::move(media.xa_media_ids);
    LoadSystemMessages(disc, content);
    LoadWorldMap(disc, content.world_map);
    return content;
}

} // namespace

extern "C" bool engine_cook_pack(const char* source, core::Span<const core::Str> mods, const char* output_pk4,
                                 core::Str* error) {
    if (error) error->clear();
    if (!source || !*source || !output_pk4 || !*output_pk4) {
        if (error) *error = "missing source or output pack path";
        return false;
    }
    try {
        auto reader = std::make_shared<DiscSource>();
        if (const auto ok = reader->Open(source); !ok) throw std::runtime_error(ok.error());
        const auto index = reader->ListFiles();
        const DiscSource& raw_disc = *reader;
        auto mounted = MakeDiscMount(reader);
        if (!mounted) throw std::runtime_error("cannot index the source");
        io::Vfs files;
        files.Add(std::move(*mounted));
        const auto overlays = OverlayFiles(mods);
        const CatalogSource disc(files, index, mods.empty() ? nullptr : &overlays);

        std::vector<PendingZipItem> audio_pending;
        std::exception_ptr audio_error;
        GameContent content{};
        {
            std::jthread audio_thread([&]() {
                try {
                    AppendAudioEntries(source, audio_pending);
                } catch (...) {
                    audio_error = std::current_exception();
                }
            });
            content = LoadFullContent(raw_disc, disc);
        }
        if (audio_error) std::rethrow_exception(audio_error);
        std::vector<PendingZipItem> pending;
        pending.push_back({Str{kPackTomlPath}, "manifest", StringBytes(BuildPackToml()), "{}"});
        pending.insert(pending.end(), std::make_move_iterator(audio_pending.begin()),
                       std::make_move_iterator(audio_pending.end()));
        AppendCookedContentEntries(content, pending);
        std::vector<CookedZipItem> entries = CookZipItemsParallel(std::move(pending));
        std::ranges::sort(entries, {}, &CookedZipItem::path);
        static const sim::PrototypeDb empty{};
        const Str manifest_json = BuildCookManifestJson(entries, content.CatalogPtr() ? *content.CatalogPtr() : empty);
        entries.push_back(MakeZipItem(Str{kManifestPath}, "manifest", StringBytes(manifest_json)));
        WriteDeterministicZipAtomic(entries, std::filesystem::path(output_pk4));
        return true;
    } catch (const std::exception& e) {
        if (error) *error = e.what();
        return false;
    }
}

} // namespace bof3::assets::import
