#pragma once

// BOF3 game-module IGameAssetExtractor wrapping CatalogSource / DiscSource.
// Zero duplicated disc decoders: delegates all disc/overlay enumeration to CatalogSource.

#include <bof3/assets/import/catalog_source.hpp>
#include <engine/core/cook/asset_pipeline.hpp>
#include <engine/core/vfs/vfs.hpp>

#include <vector>

namespace bof3::assets::import {

struct DecodedUiAsset {
    Str virtual_path{};
    u32 width = 0u;
    u32 height = 0u;
    std::vector<byte> rgba{};
};

[[nodiscard]] Expected<std::vector<DecodedUiAsset>, Str> DecodeUiChromeAssets(const CatalogSource& source);

class DiscAssetExtractor final : public core::cook::IGameAssetExtractor {
public:
    explicit DiscAssetExtractor(const CatalogSource& source);
    explicit DiscAssetExtractor(const DiscSource& disc, const io::Vfs* overlays = nullptr);

    [[nodiscard]] StrView ExtractorId() const noexcept override { return "bof3.disc_catalog"; }
    [[nodiscard]] StrView PipelineVersion() const noexcept override { return "1.2.0"; }
    [[nodiscard]] Expected<Str, Str> ComputeSourceFingerprint() const override;
    [[nodiscard]] Expected<void, Str> ExtractAssets(const AssetCallback& on_asset,
                                                    const ProgressCallback& on_progress) const override;

private:
    [[nodiscard]] std::vector<DiscFileEntry> SortedEntries() const;

    CatalogSource m_catalog;
};

} // namespace bof3::assets::import
