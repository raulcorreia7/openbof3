#pragma once

// Reusable generic IAssetPostProcessor stages (zero title-specific coupling).

#include <engine/core/cook/asset_pipeline.hpp>

namespace core::cook {

struct PixelTextureConfig {
    static constexpr u8 kDefaultAlphaCutout = 128u;
    static constexpr u8 kDefaultEmissiveLuma = 220u;

    u8 alpha_cutout_threshold = kDefaultAlphaCutout;
    bool premultiply_alpha = false;
    bool derive_contact_mask = true;
    bool derive_normal_hint = true;
    bool derive_emissive_hint = true;
    u8 emissive_luma_threshold = kDefaultEmissiveLuma;
};

class PixelFaithfulTexturePostProcessor final : public IAssetPostProcessor {
public:
    explicit PixelFaithfulTexturePostProcessor(PixelTextureConfig config = {}) noexcept : m_config(config) {}

    [[nodiscard]] StrView StageId() const noexcept override { return "pixel_faithful_texture"; }
    [[nodiscard]] StrView StageVersion() const noexcept override { return "1.0.0"; }
    [[nodiscard]] Str ConfigHash() const override;
    [[nodiscard]] bool AppliesTo(AssetKind kind) const noexcept override { return kind == AssetKind::Texture2D; }
    [[nodiscard]] bool Process(const RawExtractedAsset& input, CookedAssetArtifact& artifact, Str& err) const override;

    void SetConfig(PixelTextureConfig config) noexcept { m_config = config; }
    [[nodiscard]] const PixelTextureConfig& Config() const noexcept { return m_config; }

private:
    PixelTextureConfig m_config;
};

struct MaterialDescriptorConfig {
    static constexpr f32 kDefaultRoughness = 0.85f;

    Str default_surface = "matte";
    f32 default_roughness = kDefaultRoughness;
    f32 default_metallic = 0.0f;
    bool allow_water_foam = true;
};

class SurfaceMaterialDescriptorPostProcessor final : public IAssetPostProcessor {
public:
    explicit SurfaceMaterialDescriptorPostProcessor(MaterialDescriptorConfig config = {})
        : m_config(std::move(config)) {}

    [[nodiscard]] StrView StageId() const noexcept override { return "surface_material_descriptor"; }
    [[nodiscard]] StrView StageVersion() const noexcept override { return "1.0.0"; }
    [[nodiscard]] Str ConfigHash() const override;
    [[nodiscard]] bool AppliesTo(AssetKind kind) const noexcept override { return kind == AssetKind::MaterialDesc; }
    [[nodiscard]] bool Process(const RawExtractedAsset& input, CookedAssetArtifact& artifact, Str& err) const override;

    void SetConfig(MaterialDescriptorConfig config) { m_config = std::move(config); }
    [[nodiscard]] const MaterialDescriptorConfig& Config() const noexcept { return m_config; }

private:
    MaterialDescriptorConfig m_config;
};

struct AudioPostProcessConfig {
    bool passthrough_vanilla_0lsb = true;
    f32 target_peak_dbfs = -1.0f;
};

class AudioNormalizationPostProcessor final : public IAssetPostProcessor {
public:
    explicit AudioNormalizationPostProcessor(AudioPostProcessConfig config = {}) noexcept : m_config(config) {}

    [[nodiscard]] StrView StageId() const noexcept override { return "audio_normalization"; }
    [[nodiscard]] StrView StageVersion() const noexcept override { return "1.0.0"; }
    [[nodiscard]] Str ConfigHash() const override;
    [[nodiscard]] bool AppliesTo(AssetKind kind) const noexcept override { return kind == AssetKind::AudioClip; }
    [[nodiscard]] bool Process(const RawExtractedAsset& input, CookedAssetArtifact& artifact, Str& err) const override;

    void SetConfig(AudioPostProcessConfig config) noexcept { m_config = config; }
    [[nodiscard]] const AudioPostProcessConfig& Config() const noexcept { return m_config; }

private:
    AudioPostProcessConfig m_config;
};

struct DataTableConfig {
    bool require_object_or_array = true;
    bool sort_object_keys = true;
};

class SchemaDataTablePostProcessor final : public IAssetPostProcessor {
public:
    explicit SchemaDataTablePostProcessor(DataTableConfig config = {}) noexcept : m_config(config) {}

    [[nodiscard]] StrView StageId() const noexcept override { return "schema_data_table"; }
    [[nodiscard]] StrView StageVersion() const noexcept override { return "1.0.0"; }
    [[nodiscard]] Str ConfigHash() const override;
    [[nodiscard]] bool AppliesTo(AssetKind kind) const noexcept override { return kind == AssetKind::DataTable; }
    [[nodiscard]] bool Process(const RawExtractedAsset& input, CookedAssetArtifact& artifact, Str& err) const override;

    void SetConfig(DataTableConfig config) noexcept { m_config = config; }
    [[nodiscard]] const DataTableConfig& Config() const noexcept { return m_config; }

private:
    DataTableConfig m_config;
};

} // namespace core::cook
