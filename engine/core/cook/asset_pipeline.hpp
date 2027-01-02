#pragma once

// Pluggable one-time startup asset post-processing pipeline.
// Pure C++23, OS-header-free (serializes cache index via core::json).

#include <engine/core/scalars.hpp>
#include <engine/core/strings.hpp>
#include <engine/core/types.hpp>
#include <engine/core/vfs/mount.hpp>

#include <ankerl/unordered_dense.h>
#include <array>
#include <functional>
#include <memory>
#include <vector>

namespace core::cook {

enum class AssetKind : u8 {
    Texture2D = 0u,
    MaterialDesc = 1u,
    AudioClip = 2u,
    DataTable = 3u,
    Mesh = 4u,
    Animation = 5u,
    Shader = 6u,
};

[[nodiscard]] StrView AssetKindName(AssetKind kind) noexcept;
[[nodiscard]] Opt<AssetKind> ParseAssetKind(StrView name) noexcept;

struct AssetCookKey {
    Str source_hash;
    Str pipeline_version;
    Str stage_config_hash;
    Str dep_hash;

    [[nodiscard]] Str ComputeCompositeKey() const;
};

struct RawExtractedAsset {
    Str virtual_path;
    AssetKind kind = AssetKind::DataTable;
    Str source_hash;
    Str dep_hash;
    Str mime_or_format;
    u32 width = 0u;
    u32 height = 0u;
    u32 sample_rate = 0u;
    u16 channels = 0u;
    std::vector<byte> raw_bytes;
    ankerl::unordered_dense::map<Str, Str> metadata;
};

struct CookedAssetArtifact {
    Str virtual_path;
    AssetKind kind = AssetKind::DataTable;
    Str output_format;
    std::vector<byte> cooked_bytes;
    ankerl::unordered_dense::map<Str, Str> metadata;
    std::vector<Str> applied_stages;
};

struct CookProgress {
    usize completed = 0u;
    usize total = 0u;
    f32 fraction = 0.0f;
    Str current_asset;
    Str stage_name;
    Str phase;
};

struct CookRunSummary {
    usize total_assets = 0u;
    usize cooked_count = 0u;
    usize cache_hit_count = 0u;
    bool warm_boot_fast_path = false;
    f64 elapsed_ms = 0.0;
};

struct CookedAssetRecord {
    Str virtual_path;
    AssetKind kind = AssetKind::DataTable;
    Str output_format;
    Str composite_key;
    Str source_hash;
    Str stage_config_hash;
    usize byte_size = 0u;
    std::vector<Str> applied_stages;
    ankerl::unordered_dense::map<Str, Str> metadata;
};

class IGameAssetExtractor {
public:
    using AssetCallback = std::function<Expected<void, Str>(RawExtractedAsset)>;
    using ProgressCallback = std::function<void(const CookProgress&)>;

    virtual ~IGameAssetExtractor() = default;

    [[nodiscard]] virtual StrView ExtractorId() const noexcept = 0;
    [[nodiscard]] virtual StrView PipelineVersion() const noexcept = 0;
    [[nodiscard]] virtual Expected<Str, Str> ComputeSourceFingerprint() const = 0;
    [[nodiscard]] virtual Expected<void, Str> ExtractAssets(const AssetCallback& on_asset,
                                                            const ProgressCallback& on_progress) const = 0;
};

class IAssetPostProcessor {
public:
    virtual ~IAssetPostProcessor() = default;

    [[nodiscard]] virtual StrView StageId() const noexcept = 0;
    [[nodiscard]] virtual StrView StageVersion() const noexcept = 0;
    [[nodiscard]] virtual Str ConfigHash() const = 0;
    [[nodiscard]] virtual bool AppliesTo(AssetKind kind) const noexcept = 0;
    [[nodiscard]] virtual bool Process(const RawExtractedAsset& input, CookedAssetArtifact& artifact,
                                       Str& err) const = 0;
};

class StartupAssetCooker {
public:
    static constexpr StrView kLegacyCookedPrefix = "legacy-cooked/";
    static constexpr std::array<byte, 4u> kBinaryCacheMagic{byte{'O'}, byte{'B'}, byte{'C'}, byte{'K'}};
    static constexpr u32 kBinaryCacheVersion = 2u;

    void AddPostProcessor(std::unique_ptr<IAssetPostProcessor> processor);
    void ClearPostProcessors() noexcept;

    [[nodiscard]] Str StageChainHash() const;
    [[nodiscard]] Str StageConfigHashFor(AssetKind kind) const;

    [[nodiscard]] Expected<CookRunSummary, Str>
    RunStartupCook(IGameAssetExtractor& extractor, const std::function<void(const CookProgress&)>& on_progress = {});

    [[nodiscard]] Str SerializeCacheIndexJson() const;
    [[nodiscard]] Expected<void, Str> LoadCacheIndexJson(StrView json_text);

    [[nodiscard]] std::vector<byte> SerializeCacheIndexBinary() const;
    [[nodiscard]] std::vector<byte> SerializeCacheIndexBinaryCompressed() const;
    [[nodiscard]] Expected<void, Str> LoadCacheIndexBinary(ByteSpan binary_blob);

    [[nodiscard]] const std::vector<CookedAssetRecord>& InspectCatalog() const noexcept { return m_catalog; }
    [[nodiscard]] Str InspectCatalogJson() const;

    [[nodiscard]] Expected<CookedAssetRecord, Str> RecookAsset(IGameAssetExtractor& extractor, StrView virtual_path,
                                                               bool force = true);

    [[nodiscard]] std::shared_ptr<const io::Mount> BuildReadOnlyMount() const;

private:
    [[nodiscard]] bool CanUseWarmBootFastPath(StrView extractor_id, StrView pipeline_version, StrView fingerprint,
                                              StrView stage_chain_hash) const noexcept;
    [[nodiscard]] Expected<CookedAssetArtifact, Str> RunStages(const RawExtractedAsset& input,
                                                               Str& last_stage_out) const;
    struct CookStepStats {
        usize cooked_count = 0u;
        usize hit_count = 0u;
        Str stage_name;
        Str phase;
    };

    [[nodiscard]] static CookedAssetRecord MakeRecord(const RawExtractedAsset& input,
                                                      const CookedAssetArtifact& artifact, const AssetCookKey& key,
                                                      const Str& composite_key);
    [[nodiscard]] Expected<CookedAssetRecord, Str> CookOneAsset(const RawExtractedAsset& raw, StrView pipeline_version,
                                                                CookStepStats& stats, bool force = false);

    std::vector<std::unique_ptr<IAssetPostProcessor>> m_processors;
    ankerl::unordered_dense::map<Str, CookedAssetArtifact> m_artifact_cache;
    std::vector<CookedAssetRecord> m_catalog;
    Str m_last_extractor_id;
    Str m_last_pipeline_version;
    Str m_last_source_fingerprint;
    Str m_last_stage_chain_hash;
    bool m_index_loaded = false;
};

} // namespace core::cook
