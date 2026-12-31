#include <engine/core/clock.hpp>
#include <engine/core/cook/asset_pipeline.hpp>
#include <engine/core/json/json.hpp>
#include <engine/core/sha256.hpp>
#include <engine/core/vfs/path.hpp>

#include <algorithm>
#include <array>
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

void HashField(SHA256Hasher& hasher, StrView field) noexcept {
    hasher.Update(field);
    hasher.Update(kKeySeparator);
}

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
    SHA256Hasher hasher;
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
    SHA256Hasher hasher;
    for (const auto& proc : m_processors) {
        HashField(hasher, proc->StageId());
        HashField(hasher, proc->StageVersion());
        HashField(hasher, proc->ConfigHash());
    }
    return hasher.FinalizeHex();
}

Str StartupAssetCooker::StageConfigHashFor(AssetKind kind) const {
    SHA256Hasher hasher;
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
    const Str src_hash = raw.source_hash.empty() ? Sha256Hex(raw.raw_bytes) : raw.source_hash;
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

    const Str src_hash = found->source_hash.empty() ? Sha256Hex(found->raw_bytes) : found->source_hash;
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
