#include <engine/core/blake3.hpp>
#include <engine/core/bytes.hpp>
#include <engine/core/clock.hpp>
#include <engine/core/cook/asset_pipeline.hpp>
#include <engine/core/json/json.hpp>
#include <engine/core/vfs/async_vfs.hpp>
#include <engine/core/vfs/path.hpp>

#include <algorithm>
#include <array>
#include <cstring>
#include <limits>
#include <span>
#include <utility>

namespace core::cook {
namespace {

constexpr StrView kHexDigits = "0123456789abcdef";
constexpr usize kHexNibbleShift = 4u;
constexpr u8 kHexLowMask = 0x0Fu;
constexpr u8 kHexDecimalBase = 10u;
constexpr usize kCacheJsonReserveBytes = 1024u;
constexpr f64 kMsPerSecond = 1000.0;
constexpr StrView kKeySeparator = "\x1F";
constexpr usize kBinaryHeaderBytes = 16u;
constexpr usize kMaxCompressedCacheBytes = 512u * 1024u * 1024u;
constexpr std::array<byte, 4u> kZstdFrameMagic{byte{0x28u}, byte{0xB5u}, byte{0x2Fu}, byte{0xFDu}};
constexpr std::array<byte, 4u> kZlibFallbackMagic{byte{'O'}, byte{'B'}, byte{'Z'}, byte{'1'}};

[[nodiscard]] bool HasCompressedCacheMagic(ByteSpan blob) noexcept {
    if (blob.size() < 4u) return false;
    return std::memcmp(blob.data(), kZstdFrameMagic.data(), kZstdFrameMagic.size()) == 0 ||
           std::memcmp(blob.data(), kZlibFallbackMagic.data(), kZlibFallbackMagic.size()) == 0;
}

void HashField(Blake3& hasher, StrView field) noexcept {
    hasher.Update(field);
    hasher.Update(kKeySeparator);
}

void AppendBytes(std::vector<byte>& out, ByteSpan data) {
    out.insert(out.end(), data.begin(), data.end());
}

// u32 little-endian length prefix followed by the raw UTF-8 bytes.
void AppendBinaryStr(std::vector<byte>& out, StrView text) {
    AppendLe(out, static_cast<u32>(text.size()));
    AppendBytes(out, std::as_bytes(std::span{text}));
}

class BinaryReader {
public:
    explicit BinaryReader(ByteSpan span) noexcept : m_span(span) {}

    [[nodiscard]] usize Remaining() const noexcept { return m_span.size() - m_pos; }

    [[nodiscard]] Expected<u8, Str> ReadU8() noexcept {
        if (Remaining() < sizeof(u8)) return std::unexpected(Str{"truncated binary cache index"});
        return std::to_integer<u8>(m_span[m_pos++]);
    }

    [[nodiscard]] Expected<u32, Str> ReadU32() noexcept {
        if (Remaining() < sizeof(u32)) return std::unexpected(Str{"truncated binary cache index"});
        const u32 v = LoadLe<u32>(m_span.data() + m_pos);
        m_pos += sizeof(u32);
        return v;
    }

    [[nodiscard]] Expected<u64, Str> ReadU64() noexcept {
        if (Remaining() < sizeof(u64)) return std::unexpected(Str{"truncated binary cache index"});
        const u64 v = LoadLe<u64>(m_span.data() + m_pos);
        m_pos += sizeof(u64);
        return v;
    }

    [[nodiscard]] Expected<Str, Str> ReadStr() {
        auto len = ReadU32();
        if (!len) return std::unexpected(std::move(len.error()));
        if (Remaining() < static_cast<usize>(*len)) return std::unexpected(Str{"truncated string in binary cache"});
        Str out(reinterpret_cast<const char*>(m_span.data() + m_pos), static_cast<usize>(*len));
        m_pos += static_cast<usize>(*len);
        return out;
    }

    [[nodiscard]] Expected<Blake3Digest, Str> ReadDigest() noexcept {
        if (Remaining() < kBlake3DigestSize) return std::unexpected(Str{"truncated digest in binary cache"});
        Blake3Digest out{};
        std::memcpy(out.data(), m_span.data() + m_pos, kBlake3DigestSize);
        m_pos += kBlake3DigestSize;
        return out;
    }

    [[nodiscard]] Expected<std::vector<byte>, Str> ReadBytes(u64 byte_count) {
        if (byte_count > static_cast<u64>(Remaining())) {
            return std::unexpected(Str{"truncated payload blob in binary cache"});
        }
        const auto count = static_cast<usize>(byte_count);
        std::vector<byte> out(count);
        if (count > 0u) {
            std::memcpy(out.data(), m_span.data() + m_pos, count);
            m_pos += count;
        }
        return out;
    }

private:
    ByteSpan m_span;
    usize m_pos = 0u;
};

[[nodiscard]] Str EncodeHex(ByteSpan bytes) {
    Str out;
    out.reserve(bytes.size() * 2u);
    for (const byte b : bytes) {
        const auto v = std::to_integer<u8>(b);
        out.push_back(kHexDigits[v >> kHexNibbleShift]);
        out.push_back(kHexDigits[v & kHexLowMask]);
    }
    return out;
}

[[nodiscard]] Opt<u8> HexNibble(c8 ch) noexcept {
    if (ch >= '0' && ch <= '9') return static_cast<u8>(ch - '0');
    if (ch >= 'a' && ch <= 'f') return static_cast<u8>(ch - 'a' + kHexDecimalBase);
    if (ch >= 'A' && ch <= 'F') return static_cast<u8>(ch - 'A' + kHexDecimalBase);
    return std::nullopt;
}

[[nodiscard]] Expected<std::vector<byte>, Str> DecodeHex(StrView hex) {
    if ((hex.size() % 2u) != 0u) return std::unexpected(Str{"odd hex payload length"});
    std::vector<byte> out;
    out.reserve(hex.size() / 2u);
    for (usize i = 0u; i < hex.size(); i += 2u) {
        const auto hi = HexNibble(hex[i]);
        const auto lo = HexNibble(hex[i + 1u]);
        if (!hi || !lo) return std::unexpected(Str{"invalid hex character in cache payload"});
        out.push_back(static_cast<byte>((*hi << kHexNibbleShift) | *lo));
    }
    return out;
}

[[nodiscard]] Str NormalizeVirtualPath(StrView raw_path) {
    if (auto norm = io::NormalizePath(raw_path); norm.has_value()) return *norm;
    return Str{raw_path};
}

[[nodiscard]] std::vector<std::pair<Str, Str>> SortedMetadata(const ankerl::unordered_dense::map<Str, Str>& meta) {
    std::vector<std::pair<Str, Str>> pairs;
    pairs.reserve(meta.size());
    for (const auto& [k, v] : meta) pairs.emplace_back(k, v);
    std::ranges::sort(pairs, [](const auto& a, const auto& b) { return a.first < b.first; });
    return pairs;
}

void WriteMetadataObject(json::Writer& writer, const ankerl::unordered_dense::map<Str, Str>& meta) {
    writer.BeginObject();
    for (const auto& [k, v] : SortedMetadata(meta)) {
        writer.Key(k).value(v);
    }
    writer.EndObject();
}

void WriteRecordJson(json::Writer& writer, const CookedAssetRecord& rec, const CookedAssetArtifact* artifact) {
    writer.BeginObject();
    writer.Key("virtual_path").value(rec.virtual_path);
    writer.Key("kind").value(AssetKindName(rec.kind));
    writer.Key("output_format").value(rec.output_format);
    writer.Key("composite_key").value(rec.composite_key);
    writer.Key("source_hash").value(rec.source_hash);
    writer.Key("stage_config_hash").value(rec.stage_config_hash);
    writer.Key("byte_size").value(rec.byte_size);
    writer.Key("applied_stages").BeginArray();
    for (const auto& stage : rec.applied_stages) writer.value(stage);
    writer.EndArray();
    writer.Key("metadata");
    WriteMetadataObject(writer, rec.metadata);
    if (artifact != nullptr) {
        writer.Key("payload_hex").value(EncodeHex(artifact->cooked_bytes));
    }
    writer.EndObject();
}

[[nodiscard]] Expected<CookedAssetRecord, Str> ParseRecordFromJson(const json::Value& obj,
                                                                   CookedAssetArtifact& out_artifact) {
    const auto* path_v = obj.find("virtual_path");
    const auto* kind_v = obj.find("kind");
    const auto* key_v = obj.find("composite_key");
    if (!path_v || !kind_v || !key_v) return std::unexpected(Str{"cache entry missing required fields"});
    const auto path = path_v->AsString();
    const auto kind_str = kind_v->AsString();
    const auto key = key_v->AsString();
    if (!path || !kind_str || !key) return std::unexpected(Str{"cache entry has non-string required field"});
    const auto kind = ParseAssetKind(*kind_str);
    if (!kind) return std::unexpected(Str{"cache entry has unknown asset kind"});

    CookedAssetRecord rec{};
    rec.virtual_path = Str{*path};
    rec.kind = *kind;
    rec.composite_key = Str{*key};
    if (const auto* fmt = obj.find("output_format"); fmt && fmt->AsString()) rec.output_format = Str{*fmt->AsString()};
    if (const auto* sh = obj.find("source_hash"); sh && sh->AsString()) rec.source_hash = Str{*sh->AsString()};
    if (const auto* sc = obj.find("stage_config_hash"); sc && sc->AsString()) {
        rec.stage_config_hash = Str{*sc->AsString()};
    }
    if (const auto* stages = obj.find("applied_stages"); stages && stages->AsArray()) {
        for (const auto& s : *stages->AsArray()) {
            if (auto sv = s.AsString()) rec.applied_stages.emplace_back(*sv);
        }
    }
    if (const auto* meta = obj.find("metadata"); meta && meta->AsObject()) {
        for (const auto& [k, v] : *meta->AsObject()) {
            if (auto sv = v.AsString()) rec.metadata[k] = Str{*sv};
        }
    }
    out_artifact = CookedAssetArtifact{
        .virtual_path = rec.virtual_path,
        .kind = rec.kind,
        .output_format = rec.output_format,
        .cooked_bytes = {},
        .metadata = rec.metadata,
        .applied_stages = rec.applied_stages,
    };
    if (const auto* hex = obj.find("payload_hex"); hex && hex->AsString()) {
        auto bytes = DecodeHex(*hex->AsString());
        if (!bytes) return std::unexpected(std::move(bytes.error()));
        out_artifact.cooked_bytes = std::move(*bytes);
    }
    rec.byte_size = out_artifact.cooked_bytes.size();
    return rec;
}

[[nodiscard]] f64 ElapsedMsSince(core::FrameClock& timer) noexcept {
    return timer.Tick() * kMsPerSecond;
}

struct AssetKindEntry {
    AssetKind kind;
    StrView name;
};

constexpr std::array<AssetKindEntry, 7u> kAssetKindTable{{
    {AssetKind::Texture2D, "Texture2D"},
    {AssetKind::MaterialDesc, "MaterialDesc"},
    {AssetKind::AudioClip, "AudioClip"},
    {AssetKind::DataTable, "DataTable"},
    {AssetKind::Mesh, "Mesh"},
    {AssetKind::Animation, "Animation"},
    {AssetKind::Shader, "Shader"},
}};

} // namespace

StrView AssetKindName(AssetKind kind) noexcept {
    for (const auto& entry : kAssetKindTable) {
        if (entry.kind == kind) return entry.name;
    }
    return "Unknown";
}

Opt<AssetKind> ParseAssetKind(StrView name) noexcept {
    for (const auto& entry : kAssetKindTable) {
        if (entry.name == name) return entry.kind;
    }
    return std::nullopt;
}

Str AssetCookKey::ComputeCompositeKey() const {
    Blake3 hasher;
    HashField(hasher, source_hash);
    HashField(hasher, pipeline_version);
    HashField(hasher, stage_config_hash);
    HashField(hasher, dep_hash);
    return hasher.FinalizeHex();
}

void StartupAssetCooker::AddPostProcessor(std::unique_ptr<IAssetPostProcessor> processor) {
    if (processor != nullptr) {
        m_processors.push_back(std::move(processor));
    }
}

void StartupAssetCooker::ClearPostProcessors() noexcept {
    m_processors.clear();
}

Str StartupAssetCooker::StageChainHash() const {
    Blake3 hasher;
    for (const auto& proc : m_processors) {
        HashField(hasher, proc->StageId());
        HashField(hasher, proc->StageVersion());
        HashField(hasher, proc->ConfigHash());
    }
    return hasher.FinalizeHex();
}

Str StartupAssetCooker::StageConfigHashFor(AssetKind kind) const {
    Blake3 hasher;
    HashField(hasher, AssetKindName(kind));
    for (const auto& proc : m_processors) {
        if (!proc->AppliesTo(kind)) continue;
        HashField(hasher, proc->StageId());
        HashField(hasher, proc->StageVersion());
        HashField(hasher, proc->ConfigHash());
    }
    return hasher.FinalizeHex();
}

bool StartupAssetCooker::CanUseWarmBootFastPath(StrView extractor_id, StrView pipeline_version, StrView fingerprint,
                                                StrView stage_chain_hash) const noexcept {
    if (!m_index_loaded) return false;
    if (m_last_extractor_id != extractor_id || m_last_pipeline_version != pipeline_version ||
        m_last_source_fingerprint != fingerprint || m_last_stage_chain_hash != stage_chain_hash) {
        return false;
    }
    return std::ranges::all_of(
        m_catalog, [this](const auto& rec) noexcept { return m_artifact_cache.contains(rec.composite_key); });
}

Expected<CookedAssetArtifact, Str> StartupAssetCooker::RunStages(const RawExtractedAsset& input,
                                                                 Str& last_stage_out) const {
    CookedAssetArtifact artifact{};
    artifact.virtual_path = NormalizeVirtualPath(input.virtual_path);
    artifact.kind = input.kind;
    artifact.output_format = input.mime_or_format;
    artifact.cooked_bytes = input.raw_bytes;
    artifact.metadata = input.metadata;

    for (const auto& proc : m_processors) {
        if (!proc->AppliesTo(input.kind)) continue;
        Str err;
        if (!proc->Process(input, artifact, err)) {
            return std::unexpected(Str{"stage '"} + Str{proc->StageId()} + "' failed on '" + artifact.virtual_path +
                                   "': " + err);
        }
        artifact.applied_stages.emplace_back(proc->StageId());
        last_stage_out = Str{proc->StageId()};
    }
    return artifact;
}

CookedAssetRecord StartupAssetCooker::MakeRecord(const RawExtractedAsset& input, const CookedAssetArtifact& artifact,
                                                 const AssetCookKey& key, const Str& composite_key) {
    return CookedAssetRecord{
        .virtual_path = artifact.virtual_path,
        .kind = input.kind,
        .output_format = artifact.output_format,
        .composite_key = composite_key,
        .source_hash = key.source_hash,
        .stage_config_hash = key.stage_config_hash,
        .byte_size = artifact.cooked_bytes.size(),
        .applied_stages = artifact.applied_stages,
        .metadata = artifact.metadata,
    };
}

Expected<CookedAssetRecord, Str> StartupAssetCooker::CookOneAsset(const RawExtractedAsset& raw,
                                                                  StrView pipeline_version, CookStepStats& stats) {
    const Str src_hash = raw.source_hash.empty() ? Blake3::Hex(raw.raw_bytes) : raw.source_hash;
    const AssetCookKey key{src_hash, Str{pipeline_version}, StageConfigHashFor(raw.kind), raw.dep_hash};
    const Str comp_key = key.ComputeCompositeKey();
    stats.stage_name.clear();
    stats.phase = "cache_hit";

    auto it = m_artifact_cache.find(comp_key);
    if (it == m_artifact_cache.end()) {
        auto cooked = RunStages(raw, stats.stage_name);
        if (!cooked) return std::unexpected(std::move(cooked.error()));
        it = m_artifact_cache.emplace(comp_key, std::move(*cooked)).first;
        ++stats.cooked_count;
        stats.phase = "process";
    } else {
        ++stats.hit_count;
    }
    return MakeRecord(raw, it->second, key, comp_key);
}

Expected<CookRunSummary, Str>
StartupAssetCooker::RunStartupCook(IGameAssetExtractor& extractor,
                                   const std::function<void(const CookProgress&)>& on_progress) {
    core::FrameClock start{};
    auto fingerprint = extractor.ComputeSourceFingerprint();
    if (!fingerprint) return std::unexpected(std::move(fingerprint.error()));

    const Str chain_hash = StageChainHash();
    const StrView ext_id = extractor.ExtractorId();
    const StrView pipe_ver = extractor.PipelineVersion();
    if (CanUseWarmBootFastPath(ext_id, pipe_ver, *fingerprint, chain_hash)) {
        const usize total = m_catalog.size();
        if (on_progress) on_progress(CookProgress{total, total, 1.0f, "", "", "warm_cache_hit"});
        return CookRunSummary{total, 0u, total, true, ElapsedMsSince(start)};
    }

    std::vector<RawExtractedAsset> extracted;
    auto ext_res = extractor.ExtractAssets(
        [&](RawExtractedAsset asset) -> Expected<void, Str> {
            extracted.push_back(std::move(asset));
            return {};
        },
        on_progress);
    if (!ext_res) return std::unexpected(std::move(ext_res.error()));

    std::vector<CookedAssetRecord> next_catalog;
    next_catalog.reserve(extracted.size());
    CookStepStats stats{};

    for (usize i = 0u; i < extracted.size(); ++i) {
        auto rec = CookOneAsset(extracted[i], pipe_ver, stats);
        if (!rec) return std::unexpected(std::move(rec.error()));
        if (on_progress) {
            const f32 frac = static_cast<f32>(i + 1u) / static_cast<f32>(extracted.size());
            on_progress(CookProgress{i + 1u, extracted.size(), frac, rec->virtual_path, stats.stage_name, stats.phase});
        }
        next_catalog.push_back(std::move(*rec));
    }

    std::ranges::sort(next_catalog, [](const auto& a, const auto& b) { return a.virtual_path < b.virtual_path; });
    m_catalog = std::move(next_catalog);
    m_last_extractor_id = Str{ext_id};
    m_last_pipeline_version = Str{pipe_ver};
    m_last_source_fingerprint = std::move(*fingerprint);
    m_last_stage_chain_hash = chain_hash;
    m_index_loaded = true;
    return CookRunSummary{m_catalog.size(), stats.cooked_count, stats.hit_count, false, ElapsedMsSince(start)};
}

Str StartupAssetCooker::SerializeCacheIndexJson() const {
    json::Writer w{kCacheJsonReserveBytes};
    w.BeginObject();
    w.Key("extractor_id").value(m_last_extractor_id);
    w.Key("pipeline_version").value(m_last_pipeline_version);
    w.Key("source_fingerprint").value(m_last_source_fingerprint);
    w.Key("stage_chain_hash").value(m_last_stage_chain_hash);
    w.Key("entries").BeginArray();
    for (const auto& rec : m_catalog) {
        const auto it = m_artifact_cache.find(rec.composite_key);
        WriteRecordJson(w, rec, it != m_artifact_cache.end() ? &it->second : nullptr);
    }
    w.EndArray();
    w.EndObject();
    return w.Take();
}

Expected<void, Str> StartupAssetCooker::LoadCacheIndexJson(StrView json_text) {
    auto parsed = json::ParseText(json_text);
    if (!parsed) return std::unexpected(std::move(parsed.error()));
    if (!parsed->IsObject()) return std::unexpected(Str{"cache index root must be a JSON object"});

    const auto* entries = parsed->find("entries");
    if (!entries || !entries->IsArray()) return std::unexpected(Str{"cache index missing 'entries' array"});

    std::vector<CookedAssetRecord> loaded_catalog;
    ankerl::unordered_dense::map<Str, CookedAssetArtifact> loaded_cache;
    for (const auto& item : *entries->AsArray()) {
        CookedAssetArtifact artifact{};
        auto rec = ParseRecordFromJson(item, artifact);
        if (!rec) return std::unexpected(std::move(rec.error()));
        loaded_cache[rec->composite_key] = std::move(artifact);
        loaded_catalog.push_back(std::move(*rec));
    }

    auto get_str = [&](StrView key) -> Str {
        if (const auto* v = parsed->find(key); v && v->AsString()) return Str{*v->AsString()};
        return {};
    };
    m_last_extractor_id = get_str("extractor_id");
    m_last_pipeline_version = get_str("pipeline_version");
    m_last_source_fingerprint = get_str("source_fingerprint");
    m_last_stage_chain_hash = get_str("stage_chain_hash");
    m_catalog = std::move(loaded_catalog);
    m_artifact_cache = std::move(loaded_cache);
    m_index_loaded = true;
    return {};
}

std::vector<byte> StartupAssetCooker::SerializeCacheIndexBinary() const {
    std::vector<byte> out;
    out.reserve(kCacheJsonReserveBytes);

    out.insert(out.end(), kBinaryCacheMagic.begin(), kBinaryCacheMagic.end());
    AppendLe(out, kBinaryCacheVersion);
    AppendLe(out, u32{0u});
    AppendLe(out, static_cast<u32>(m_catalog.size()));
    AppendBinaryStr(out, m_last_extractor_id);
    AppendBinaryStr(out, m_last_pipeline_version);
    AppendBinaryStr(out, m_last_source_fingerprint);
    AppendBinaryStr(out, m_last_stage_chain_hash);

    for (const auto& rec : m_catalog) {
        AppendBinaryStr(out, rec.virtual_path);
        out.push_back(static_cast<byte>(rec.kind));
        AppendBinaryStr(out, rec.output_format);
        AppendBinaryStr(out, rec.composite_key);
        AppendBinaryStr(out, rec.source_hash);
        AppendBinaryStr(out, rec.stage_config_hash);

        AppendLe(out, static_cast<u32>(rec.applied_stages.size()));
        for (const auto& stage : rec.applied_stages) {
            AppendBinaryStr(out, stage);
        }

        const auto sorted_meta = SortedMetadata(rec.metadata);
        AppendLe(out, static_cast<u32>(sorted_meta.size()));
        for (const auto& [k, v] : sorted_meta) {
            AppendBinaryStr(out, k);
            AppendBinaryStr(out, v);
        }

        const auto it = m_artifact_cache.find(rec.composite_key);
        const ByteSpan payload = it != m_artifact_cache.end() ? ByteSpan{it->second.cooked_bytes} : ByteSpan{};
        const Blake3Digest payload_digest = Blake3::Hash(payload);
        AppendBytes(out, std::as_bytes(std::span{payload_digest}));
        AppendLe(out, static_cast<u64>(payload.size()));
        AppendBytes(out, payload);
    }

    const Blake3Digest catalog_digest = Blake3::Hash(ByteSpan{out});
    AppendBytes(out, std::as_bytes(std::span{catalog_digest}));
    return out;
}

std::vector<byte> StartupAssetCooker::SerializeCacheIndexBinaryCompressed() const {
    std::vector<byte> raw = SerializeCacheIndexBinary();
    auto compressed = io::ZstdCompress(ByteSpan{raw});
    if (compressed && !compressed->empty() && compressed->size() < raw.size()) {
        return std::move(*compressed);
    }
    return raw;
}

Expected<void, Str> StartupAssetCooker::LoadCacheIndexBinary(ByteSpan binary_blob) {
    std::vector<byte> decompressed_storage;
    if (HasCompressedCacheMagic(binary_blob)) {
        auto inflated = io::ZstdDecompress(binary_blob, kMaxCompressedCacheBytes);
        if (!inflated) return std::unexpected(Str{"binary cache index zstd decompression failed"});
        decompressed_storage = std::move(*inflated);
        binary_blob = ByteSpan{decompressed_storage};
    }

    if (binary_blob.size() < kBinaryHeaderBytes + kBlake3DigestSize) {
        return std::unexpected(Str{"binary cache index truncated"});
    }
    if (std::memcmp(binary_blob.data(), kBinaryCacheMagic.data(), kBinaryCacheMagic.size()) != 0) {
        return std::unexpected(Str{"binary cache index bad magic"});
    }

    const ByteSpan body = binary_blob.subspan(0u, binary_blob.size() - kBlake3DigestSize);
    const ByteSpan trailer = binary_blob.subspan(binary_blob.size() - kBlake3DigestSize);
    Blake3Digest expected_digest{};
    std::memcpy(expected_digest.data(), trailer.data(), kBlake3DigestSize);
    if (Blake3::Hash(body) != expected_digest) {
        return std::unexpected(Str{"binary cache index checksum mismatch"});
    }

    BinaryReader reader{body.subspan(kBinaryCacheMagic.size())};
    const auto version = reader.ReadU32();
    const auto flags = reader.ReadU32();
    const auto entry_count = reader.ReadU32();
    if (!version || !flags || !entry_count) return std::unexpected(Str{"binary cache index header invalid"});
    if (*version != kBinaryCacheVersion) return std::unexpected(Str{"unsupported binary cache index version"});
    if (*flags != 0u) return std::unexpected(Str{"unsupported binary cache index flags"});

    auto extractor_id = reader.ReadStr();
    auto pipeline_version = reader.ReadStr();
    auto source_fingerprint = reader.ReadStr();
    auto stage_chain_hash = reader.ReadStr();
    if (!extractor_id || !pipeline_version || !source_fingerprint || !stage_chain_hash) {
        return std::unexpected(Str{"binary cache index header strings truncated"});
    }

    std::vector<CookedAssetRecord> loaded_catalog;
    ankerl::unordered_dense::map<Str, CookedAssetArtifact> loaded_cache;
    loaded_catalog.reserve(std::min<usize>(*entry_count, reader.Remaining()));

    for (u32 i = 0u; i < *entry_count; ++i) {
        auto vpath = reader.ReadStr();
        auto kind_raw = reader.ReadU8();
        auto output_format = reader.ReadStr();
        auto composite_key = reader.ReadStr();
        auto source_hash = reader.ReadStr();
        auto stage_config_hash = reader.ReadStr();
        if (!vpath || !kind_raw || !output_format || !composite_key || !source_hash || !stage_config_hash) {
            return std::unexpected(Str{"binary cache entry metadata truncated"});
        }
        if (*kind_raw > static_cast<u8>(AssetKind::Shader)) {
            return std::unexpected(Str{"binary cache entry has invalid asset kind"});
        }

        auto stage_count = reader.ReadU32();
        if (!stage_count || *stage_count > reader.Remaining()) {
            return std::unexpected(Str{"binary cache entry stage list invalid"});
        }
        std::vector<Str> stages;
        stages.reserve(*stage_count);
        for (u32 s = 0u; s < *stage_count; ++s) {
            auto st = reader.ReadStr();
            if (!st) return std::unexpected(std::move(st.error()));
            stages.push_back(std::move(*st));
        }

        auto meta_count = reader.ReadU32();
        if (!meta_count || *meta_count > reader.Remaining()) {
            return std::unexpected(Str{"binary cache entry metadata map invalid"});
        }
        ankerl::unordered_dense::map<Str, Str> meta;
        for (u32 m = 0u; m < *meta_count; ++m) {
            auto mk = reader.ReadStr();
            auto mv = reader.ReadStr();
            if (!mk || !mv) return std::unexpected(Str{"binary cache entry metadata pair truncated"});
            meta[std::move(*mk)] = std::move(*mv);
        }

        auto payload_digest = reader.ReadDigest();
        auto payload_size = reader.ReadU64();
        if (!payload_digest || !payload_size) {
            return std::unexpected(Str{"binary cache entry payload header truncated"});
        }
        auto payload_bytes = reader.ReadBytes(*payload_size);
        if (!payload_bytes) return std::unexpected(std::move(payload_bytes.error()));
        if (Blake3::Hash(*payload_bytes) != *payload_digest) {
            return std::unexpected(Str{"binary cache entry payload digest mismatch"});
        }

        const auto kind = static_cast<AssetKind>(*kind_raw);
        CookedAssetArtifact artifact{
            .virtual_path = *vpath,
            .kind = kind,
            .output_format = *output_format,
            .cooked_bytes = std::move(*payload_bytes),
            .metadata = meta,
            .applied_stages = stages,
        };
        CookedAssetRecord rec{
            .virtual_path = std::move(*vpath),
            .kind = kind,
            .output_format = std::move(*output_format),
            .composite_key = std::move(*composite_key),
            .source_hash = std::move(*source_hash),
            .stage_config_hash = std::move(*stage_config_hash),
            .byte_size = artifact.cooked_bytes.size(),
            .applied_stages = std::move(stages),
            .metadata = std::move(meta),
        };
        loaded_cache[rec.composite_key] = std::move(artifact);
        loaded_catalog.push_back(std::move(rec));
    }

    if (reader.Remaining() != 0u) {
        return std::unexpected(Str{"binary cache index has unexpected trailing bytes"});
    }

    m_last_extractor_id = std::move(*extractor_id);
    m_last_pipeline_version = std::move(*pipeline_version);
    m_last_source_fingerprint = std::move(*source_fingerprint);
    m_last_stage_chain_hash = std::move(*stage_chain_hash);
    m_catalog = std::move(loaded_catalog);
    m_artifact_cache = std::move(loaded_cache);
    m_index_loaded = true;
    return {};
}

Str StartupAssetCooker::InspectCatalogJson() const {
    json::Writer w{kCacheJsonReserveBytes};
    w.BeginObject();
    w.Key("extractor_id").value(m_last_extractor_id);
    w.Key("pipeline_version").value(m_last_pipeline_version);
    w.Key("stage_chain_hash").value(StageChainHash());
    w.Key("asset_count").value(m_catalog.size());
    w.Key("assets").BeginArray();
    for (const auto& rec : m_catalog) {
        WriteRecordJson(w, rec, nullptr);
    }
    w.EndArray();
    w.EndObject();
    return w.Take();
}

Expected<CookedAssetRecord, Str> StartupAssetCooker::RecookAsset(IGameAssetExtractor& extractor, StrView virtual_path,
                                                                 bool force) {
    const Str target = NormalizeVirtualPath(virtual_path);
    Opt<RawExtractedAsset> found;
    auto ext_res = extractor.ExtractAssets(
        [&](RawExtractedAsset asset) -> Expected<void, Str> {
            if (!found && NormalizeVirtualPath(asset.virtual_path) == target) {
                found = std::move(asset);
            }
            return {};
        },
        {});
    if (!ext_res) return std::unexpected(std::move(ext_res.error()));
    if (!found) return std::unexpected(Str{"asset not found in extractor: "} + target);

    const Str src_hash = found->source_hash.empty() ? Blake3::Hex(found->raw_bytes) : found->source_hash;
    const AssetCookKey key{src_hash, Str{extractor.PipelineVersion()}, StageConfigHashFor(found->kind),
                           found->dep_hash};
    const Str comp_key = key.ComputeCompositeKey();
    Str last_stage;

    if (force || !m_artifact_cache.contains(comp_key)) {
        auto cooked = RunStages(*found, last_stage);
        if (!cooked) return std::unexpected(std::move(cooked.error()));
        m_artifact_cache[comp_key] = std::move(*cooked);
    }
    auto rec = MakeRecord(*found, m_artifact_cache.at(comp_key), key, comp_key);
    auto it = std::ranges::find_if(m_catalog, [&](const auto& r) { return r.virtual_path == rec.virtual_path; });
    if (it != m_catalog.end()) {
        *it = rec;
    } else {
        m_catalog.push_back(rec);
        std::ranges::sort(m_catalog, [](const auto& a, const auto& b) { return a.virtual_path < b.virtual_path; });
    }
    return rec;
}

std::shared_ptr<const io::Mount> StartupAssetCooker::BuildReadOnlyMount() const {
    std::vector<io::NamedBytes> files;
    files.reserve(m_catalog.size());
    for (const auto& rec : m_catalog) {
        const auto it = m_artifact_cache.find(rec.composite_key);
        if (it == m_artifact_cache.end()) continue;
        Str mount_path;
        if (!rec.virtual_path.starts_with(kLegacyCookedPrefix)) {
            mount_path.reserve(kLegacyCookedPrefix.size() + rec.virtual_path.size());
            mount_path.append(kLegacyCookedPrefix);
        }
        mount_path.append(rec.virtual_path);
        files.push_back(io::NamedBytes{std::move(mount_path), it->second.cooked_bytes});
    }
    auto mount = io::MakeMemoryMount(std::move(files));
    return mount ? *mount : nullptr;
}

} // namespace core::cook
