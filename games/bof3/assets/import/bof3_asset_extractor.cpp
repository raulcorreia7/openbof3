#include <bof3/assets/import/bof3_asset_extractor.hpp>
#include <engine/core/json/json.hpp>
#include <engine/core/sha256.hpp>

#include "catalog_source.hpp"

#include <algorithm>
#include <utility>

namespace bof3::assets::import {
namespace {

constexpr usize kManifestReserveBytes = 512u;
constexpr usize kExtractedAssetCount = 4u;
constexpr f32 kDefaultFieldRoughness = 0.85f;
constexpr StrView kFieldSeparator = "\x1F";

[[nodiscard]] std::vector<byte> StringToBytes(StrView text) {
    std::vector<byte> out(text.size());
    std::ranges::transform(text, out.begin(), [](core::c8 ch) { return static_cast<byte>(ch); });
    return out;
}

[[nodiscard]] Str BuildEntryManifestJson(StrView category, const std::vector<DiscFileEntry>& entries) {
    core::json::Writer w{kManifestReserveBytes};
    w.BeginObject();
    w.Key("category").value(category);
    w.Key("count").value(entries.size());
    w.Key("entries").BeginArray();
    for (const auto& entry : entries) {
        w.BeginObject()
            .Key("path")
            .value(entry.path)
            .Key("lba")
            .value(entry.lba)
            .Key("size")
            .value(entry.size)
            .EndObject();
    }
    w.EndArray();
    w.EndObject();
    return w.Take();
}

[[nodiscard]] core::cook::RawExtractedAsset MakeJsonAsset(Str virtual_path, core::cook::AssetKind kind,
                                                          StrView payload) {
    core::cook::RawExtractedAsset asset{};
    asset.virtual_path = std::move(virtual_path);
    asset.kind = kind;
    asset.mime_or_format = "json";
    asset.raw_bytes = StringToBytes(payload);
    asset.source_hash = core::Sha256Hex(asset.raw_bytes);
    return asset;
}

[[nodiscard]] bool IsSpriteOrPalettePath(StrView path) noexcept {
    return path.ends_with(".tim") || path.ends_with(".clt") || path.ends_with(".spr") ||
           path.find("sprite") != StrView::npos || path.find("char") != StrView::npos;
}

[[nodiscard]] bool IsTableOrModulePath(StrView path) noexcept {
    return path.ends_with(".bin") || path.ends_with(".dat") || path.ends_with(".ovl") ||
           path.find("slus_") != StrView::npos || path.find("sles_") != StrView::npos;
}

} // namespace

DiscAssetExtractor::DiscAssetExtractor(const CatalogSource& source) : m_catalog(&source) {}

DiscAssetExtractor::DiscAssetExtractor(const DiscSource& disc, const io::Vfs* overlays)
    : m_disc(&disc), m_overlays(overlays) {}

std::vector<DiscFileEntry> DiscAssetExtractor::SortedEntries() const {
    std::vector<DiscFileEntry> entries;
    if (m_catalog != nullptr) {
        entries = m_catalog->ListFiles({});
    } else if (m_disc != nullptr) {
        const CatalogSource temp{*m_disc, m_overlays};
        entries = temp.ListFiles({});
    }
    std::ranges::sort(entries, [](const auto& a, const auto& b) { return a.path < b.path; });
    return entries;
}

Expected<Str, Str> DiscAssetExtractor::ComputeSourceFingerprint() const {
    const auto entries = SortedEntries();
    core::SHA256Hasher hasher;
    hasher.Update(ExtractorId());
    hasher.Update(kFieldSeparator);
    for (const auto& entry : entries) {
        hasher.Update(entry.path);
        hasher.Update(kFieldSeparator);
        hasher.Update(core::IntToStr(entry.lba));
        hasher.Update(kFieldSeparator);
        hasher.Update(core::IntToStr(entry.size));
        hasher.Update(kFieldSeparator);
    }
    return hasher.FinalizeHex();
}

Expected<void, Str> DiscAssetExtractor::ExtractAssets(const AssetCallback& on_asset,
                                                      const ProgressCallback& on_progress) const {
    const auto all_entries = SortedEntries();
    std::vector<DiscFileEntry> areas;
    std::vector<DiscFileEntry> sprites;
    std::vector<DiscFileEntry> tables;

    for (const auto& entry : all_entries) {
        if (entry.path.ends_with(".emi")) {
            areas.push_back(entry);
        } else if (IsSpriteOrPalettePath(entry.path)) {
            sprites.push_back(entry);
        } else if (IsTableOrModulePath(entry.path)) {
            tables.push_back(entry);
        }
    }

    core::json::Writer mat_w;
    mat_w.BeginObject()
        .Key("surface")
        .value("matte")
        .Key("roughness")
        .value(kDefaultFieldRoughness)
        .Key("metallic")
        .value(0.0f)
        .Key("water_foam")
        .value(true)
        .EndObject();

    core::json::Writer ui_chrome_w;
    ui_chrome_w.BeginObject()
        .Key("schema")
        .value(1u)
        .Key("mount_prefix")
        .value("legacy-cooked/ui/chrome/")
        .Key("slots")
        .BeginArray()
        .value("window_frame_9slice")
        .value("corner_ornaments")
        .value("cursor_hand")
        .value("hp_ap_gauge")
        .value("dividers")
        .value("icons_8x8")
        .EndArray()
        .EndObject();

    std::vector<core::cook::RawExtractedAsset> batch;
    batch.reserve(kExtractedAssetCount + 1u);
    batch.push_back(MakeJsonAsset("manifests/field_areas.json", core::cook::AssetKind::DataTable,
                                  BuildEntryManifestJson("field_areas", areas)));
    batch.push_back(MakeJsonAsset("manifests/sprite_palettes.json", core::cook::AssetKind::DataTable,
                                  BuildEntryManifestJson("sprite_palettes", sprites)));
    batch.push_back(MakeJsonAsset("manifests/tables.json", core::cook::AssetKind::DataTable,
                                  BuildEntryManifestJson("tables", tables)));
    batch.push_back(MakeJsonAsset("materials/field_default.json", core::cook::AssetKind::MaterialDesc, mat_w.View()));
    batch.push_back(MakeJsonAsset("ui/chrome/manifest.json", core::cook::AssetKind::DataTable, ui_chrome_w.View()));

    for (usize i = 0u; i < batch.size(); ++i) {
        const Str path_copy = batch[i].virtual_path;
        if (auto res = on_asset(std::move(batch[i])); !res) return res;
        if (on_progress) {
            const core::f32 frac = static_cast<core::f32>(i + 1u) / static_cast<core::f32>(batch.size());
            on_progress(core::cook::CookProgress{i + 1u, batch.size(), frac, path_copy, "", "extract"});
        }
    }
    return {};
}

} // namespace bof3::assets::import
