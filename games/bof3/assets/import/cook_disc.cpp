#include <bof3/assets/import/bof3_asset_extractor.hpp>
#include <bof3/assets/import/disc_mount.hpp>
#include <bof3/assets/schema/cooked_content.hpp>
#include <engine/core/bytes.hpp>
#include <engine/core/format_adapters.hpp>
#include <engine/core/json/json.hpp>
#include <engine/core/memory/string_map.hpp>
#include <engine/core/sha256.hpp>
#include <engine/core/utf8.hpp>
#include <engine/core/vfs/source.hpp>
#include <engine/core/vfs/text.hpp>
#include <engine/core/zip/writer.hpp>
#include <engine/platform/fs/source_mount.hpp>
#include <engine/platform/zip/file_mount.hpp>
#include <engine/sim/luau_host.hpp>

#include "area_sprites.hpp"
#include "catalog.hpp"
#include "importer_abi_internal.hpp"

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
#include <sdk/pack.hpp>
#include <stdexcept>
#include <thread>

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
constexpr usize kMaxZipEntries = 0xffffu;
constexpr u64 kMaxZip32Bytes = std::numeric_limits<u32>::max();
constexpr u32 kWavChunkHeaderBytes = 8u;
constexpr u32 kWavFmtChunkBytes = 16u;
constexpr u16 kWavPcmFormatTag = 1u;
constexpr u16 kWavBitsPerSample = 16u;
constexpr u32 kWavRiffHeaderPayloadBytes = 36u;
constexpr f32 kPcm16Scale = 32767.0f;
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
    std::vector<byte> raw;
    Str sha256;
    u32 raw_size = 0u;
    io::ZipCompression compression = io::ZipCompression::Stored;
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

CookedZipItem MakeZipItem(Str path, Str kind, std::vector<byte> raw, Str meta_json = "{}") {
    if (raw.size() > kMaxZip32Bytes) throw std::runtime_error("cooked entry exceeds 32-bit ZIP limit: " + path);
    CookedZipItem item{};
    item.path = std::move(path);
    item.kind = std::move(kind);
    item.meta_json = std::move(meta_json);
    item.sha256 = core::Sha256Hex(ByteSpan{raw});
    item.raw_size = static_cast<u32>(raw.size());
    item.compression = raw.empty() ? io::ZipCompression::Stored : io::ZipCompression::Zstd;
    item.raw = std::move(raw);
    return item;
}

std::vector<CookedZipItem> CookZipItemsParallel(std::vector<PendingZipItem> pending) {
    if (pending.empty()) return {};
    std::vector<CookedZipItem> entries(pending.size());
    std::vector<usize> order(pending.size());
    std::ranges::iota(order, usize{0u});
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

Str BuildPackToml() {
    return std::format("[pack]\nid = \"{}\"\nversion = \"{}\"\nrequires_sdk = \"{}\"\ntype = \"{}\"\ntitle = \"{}\"\n",
                       kCookedPackId, kPackVersion, kPackRequiresSdk, kPackType, kPackTitle);
}

void WritePrototypeCountsJson(core::json::Writer& w, const sim::PrototypeDb& db) {
    auto cats = db.Categories();
    std::ranges::sort(cats);
    w.BeginObject();
    for (const Str& cat : cats) w.Key(cat).value(db.Count(cat));
    w.EndObject();
}

Str ComputePackDigest(const auto& sorted_entries) {
    core::SHA256Hasher hasher;
    for (const auto& entry : sorted_entries) {
        const Str line = entry.path + ":" + entry.sha256 + "\n";
        hasher.Update(line);
    }
    return hasher.FinalizeHex();
}

core::StringMap<Str> ReadCookedIndex(const io::Mount& mount) {
    auto text = io::ReadText(mount, kManifestPath, kMaxZip32Bytes);
    if (!text) throw std::runtime_error("missing or unreadable cook_manifest.json");
    auto manifest = sdk::ParseCookManifest(*text);
    if (!manifest) throw std::runtime_error(manifest.error().message);
    auto& entries = manifest->entries;
    std::ranges::sort(entries, {}, &sdk::CookEntryDigest::path);
    const auto json = core::json::ParseText(*text);
    const auto* digest = json ? json->find("pack_sha256") : nullptr;
    if (!digest || digest->AsString() != ComputePackDigest(entries)) {
        throw std::runtime_error("cook_manifest.json pack_sha256 mismatch");
    }

    auto files = mount.ListFiles();
    if (!files) throw std::runtime_error("cannot list cooked archive");
    std::erase(*files, kManifestPath);
    if (!std::ranges::equal(*files, entries, {}, {}, &sdk::CookEntryDigest::path)) {
        throw std::runtime_error("cook_manifest.json must list each archive file exactly once");
    }
    core::StringMap<Str> index;
    index.reserve(entries.size());
    for (auto& entry : entries) index.emplace(std::move(entry.path), std::move(entry.sha256));
    return index;
}

struct CookedArchive {
    const io::Mount& mount;
    core::StringMap<Str> remaining;

    std::vector<byte> Read(StrView path) {
        auto it = remaining.find(path);
        if (it == remaining.end()) throw std::runtime_error("missing cooked entry: " + Str(path));
        auto bytes = io::ReadBoundedFromMount(mount, path, kMaxZip32Bytes);
        if (!bytes) throw std::runtime_error("unreadable cooked entry: " + Str(path));
        if (core::Sha256Hex(*bytes) != it->second) throw std::runtime_error("SHA-256 mismatch: " + Str(path));
        remaining.erase(it);
        return std::move(*bytes);
    }

    void CheckChunk(StrView path, auto decode) {
        if (const auto result = decode(Read(path)); !result) {
            throw std::runtime_error(Str(path) + ": " + result.error());
        }
    }
};

constexpr StrView ZipCompressionName(io::ZipCompression c) noexcept {
    switch (c) {
    case io::ZipCompression::Zstd:
        return "zstd";
    case io::ZipCompression::Deflate:
        return "deflate";
    case io::ZipCompression::Stored:
        return "store";
    }
    return "store";
}

Str BuildCookManifestJson(Span<const CookedZipItem> sorted_entries, const sim::PrototypeDb& db) {
    const Str pack_sha256 = ComputePackDigest(sorted_entries);
    core::json::Writer w;
    w.BeginObject().Key("cooker").value("openbof_cook").Key("entries").BeginArray();
    for (const CookedZipItem& e : sorted_entries) {
        const StrView comp = ZipCompressionName(e.compression);
        w.BeginObject()
            .Key("compression")
            .value(comp)
            .Key("kind")
            .value(e.kind)
            .Key("meta")
            .RawJson(e.meta_json)
            .Key("path")
            .value(e.path)
            .Key("sha256")
            .value(e.sha256)
            .Key("size")
            .value(e.raw_size)
            .EndObject();
    }
    w.EndArray()
        .Key("format_version")
        .value(kCookFormatVersion)
        .Key("pack")
        .BeginObject()
        .Key("conflicts")
        .BeginArray()
        .EndArray()
        .Key("dependencies")
        .BeginObject()
        .EndObject()
        .Key("id")
        .value(kCookedPackId)
        .Key("load_after")
        .BeginArray()
        .EndArray()
        .Key("replaces")
        .BeginArray()
        .EndArray()
        .Key("requires_sdk")
        .value(kPackRequiresSdk)
        .Key("type")
        .value(kPackType)
        .Key("version")
        .value(kPackVersion)
        .EndObject()
        .Key("pack_sha256")
        .value(pack_sha256)
        .Key("prototype_counts");
    WritePrototypeCountsJson(w, db);
    w.EndObject();
    Str out = w.Take();
    out.push_back('\n');
    return out;
}

void WriteDeterministicZipAtomic(std::vector<CookedZipItem>& all_items, const std::filesystem::path& output_path) {
    if (all_items.size() > kMaxZipEntries) throw std::runtime_error("too many entries for ZIP32 archive");
    std::ranges::sort(all_items, {}, &CookedZipItem::path);
    if (!output_path.parent_path().empty()) std::filesystem::create_directories(output_path.parent_path());

    std::vector<io::ZipWriteEntry> zip_entries;
    zip_entries.reserve(all_items.size());
    for (const CookedZipItem& item : all_items) {
        zip_entries.push_back(io::ZipWriteEntry{item.path, ByteSpan{item.raw}, item.compression});
    }
    const auto archive = io::WriteZipBytes(zip_entries);
    if (!archive) throw std::runtime_error("minizip-ng failed to serialize cooked ZIP archive");

    const std::filesystem::path temp_path = output_path.string() + ".tmp." + std::to_string(all_items.size());
    std::error_code ec;
    try {
        std::ofstream stream(temp_path, std::ios::binary | std::ios::trunc);
        if (!stream) throw std::runtime_error("cannot open temp archive for writing");
        stream.write(reinterpret_cast<const char*>(archive->data()), static_cast<std::streamsize>(archive->size()));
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
        core::json::Writer mw;
        mw.BeginObject()
            .Key("audio_format")
            .value("pcm")
            .Key("bits_per_sample")
            .value(kWavBitsPerSample)
            .Key("channels")
            .value(clips[i].channels)
            .Key("data_bytes")
            .value(data_bytes)
            .Key("sample_rate")
            .value(clips[i].sample_rate)
            .EndObject();
        entries.push_back({std::move(path), "audio", std::move(wav), mw.Take()});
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

void AppendUiChromeEntries(const CatalogSource& disc, std::vector<PendingZipItem>& entries) {
    auto assets = DecodeUiChromeAssets(disc);
    if (!assets) return;
    for (const DecodedUiAsset& item : *assets) {
        auto png = core::EncodePNG(item.width, item.height, ByteSpan{item.rgba});
        if (!png) throw std::runtime_error("cannot encode cooked UI chrome PNG: " + png.error());
        entries.push_back({item.virtual_path, "asset", std::move(*png), "{}"});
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

void VerifyCookedPack(StrView zip_path) {
    const auto mount = platform::MakeZipMount(core::PathFromUtf8(zip_path),
                                              {.max_entries = kMaxZipEntries, .max_file_size = kMaxZip32Bytes});
    if (!mount) throw std::runtime_error("cannot open zip archive: " + Str{io::VfsErrorName(mount.error())});
    CookedArchive archive{**mount, ReadCookedIndex(**mount)};
    const auto toml = archive.Read(kPackTomlPath);
    const auto pack = sdk::ParsePackManifest({reinterpret_cast<const char*>(toml.data()), toml.size()});
    if (!pack || pack->id != kCookedPackId || pack->kind != sdk::PackKind::Base) {
        throw std::runtime_error("pack.toml must declare the cooked base pack");
    }
    const auto header = DecodeCookedHeader(archive.Read(kCookedHeaderPath));
    if (!header) throw std::runtime_error(header.error());
    GameContent content;
    archive.CheckChunk(kCookedCatalogPath, [&](ByteSpan bytes) { return DecodeCookedCatalog(bytes, content); });
    for (const auto path : {kCookedSpritesPath, kCookedArtPath, kCookedEnemiesPath}) {
        archive.CheckChunk(path, DecodeRenderImageTable);
    }
    const auto animation = [](ByteSpan bytes) {
        std::vector<BattleAnimation> animations;
        return DecodeBattleAnimationShard(bytes, animations);
    };
    archive.CheckChunk(kCookedPartyAnimPath, animation);
    for (u32 i = 0u; i < header->enemy_anim_shard_count; ++i) {
        archive.CheckChunk(CookedEnemyAnimShardPath(i), animation);
    }
    for (u32 i = 0u; i < header->area_count; ++i) {
        archive.CheckChunk(CookedAreaPath(i), DecodeFieldMap);
    }
    while (!archive.remaining.empty()) {
        const auto& path = archive.remaining.begin()->first;
        if (path.starts_with("cooked/")) throw std::runtime_error("unexpected cooked chunk: " + path);
        (void)archive.Read(path);
    }
}

extern "C" bool engine_cook_pack(const char* source, core::Span<const core::Str> mods, const char* output_zip,
                                 core::Str* error) {
    if (error) error->clear();
    if (!source || !*source || !output_zip || !*output_zip) {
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
        const DiscAssetExtractor extractor{disc};
        if (const auto fp = extractor.ComputeSourceFingerprint(); !fp || fp->empty()) {
            throw std::runtime_error(fp ? Str{"empty disc source fingerprint"} : fp.error());
        }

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
        AppendUiChromeEntries(disc, pending);
        std::vector<CookedZipItem> entries = CookZipItemsParallel(std::move(pending));
        std::ranges::sort(entries, {}, &CookedZipItem::path);
        static const sim::PrototypeDb empty{};
        const Str manifest_json = BuildCookManifestJson(entries, content.CatalogPtr() ? *content.CatalogPtr() : empty);
        entries.push_back(MakeZipItem(Str{kManifestPath}, "manifest", StringBytes(manifest_json)));
        WriteDeterministicZipAtomic(entries, std::filesystem::path(output_zip));
        return true;
    } catch (const std::exception& e) {
        if (error) *error = e.what();
        return false;
    }
}

} // namespace bof3::assets::import
