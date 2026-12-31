#include <bof3/assets/import/bof3_asset_extractor.hpp>
#include <engine/core/format_adapters.hpp>
#include <engine/core/json/json.hpp>
#include <engine/core/sha256.hpp>

#include "ui_assets_internal.hpp"

#include <algorithm>
#include <array>
#include <utility>

namespace bof3::assets::import {
namespace {

constexpr usize kManifestReserveBytes = 512u;
constexpr usize kManifestCount = 5u;
constexpr StrView kFirstArchive = "bin/etc/first.emi";
constexpr StrView kStartArchive = "bin/etc/start.emi";
constexpr std::array<StrView, 15> kChromeSlots = {
    "window_frame_9slice", "corner_ornaments", "cursor_hand",   "hp_ap_gauge",   "dividers",
    "icons_8x8",           "panel_tile",       "menu_backdrop", "portrait_ryu",  "portrait_nina",
    "portrait_rei",        "portrait_teepo",   "portrait_momo", "portrait_peco", "portrait_garr",
};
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

[[nodiscard]] bool HasChromeSources(const std::vector<DiscFileEntry>& entries) {
    return std::ranges::binary_search(entries, kFirstArchive, {}, &DiscFileEntry::path) &&
           std::ranges::binary_search(entries, kStartArchive, {}, &DiscFileEntry::path);
}

using sim::RenderImage;

[[nodiscard]] RenderImage Canvas(u32 width, u32 height) {
    RenderImage result{};
    result.width = width;
    result.height = height;
    result.rgba.resize(usize{width} * height * ui_assets::kRgbaBytesPerPixel);
    return result;
}

void Blit(RenderImage& dst, const RenderImage& src, u32 x, u32 y) {
    constexpr auto kPixel = ui_assets::kRgbaBytesPerPixel;
    if (x + src.width > dst.width || y + src.height > dst.height)
        throw std::runtime_error("invalid chrome atlas dimensions");
    const auto stride = usize{src.width} * kPixel;
    for (u32 row = 0u; row < src.height; ++row) {
        const auto offset = (usize{row + y} * dst.width + x) * kPixel;
        std::copy_n(src.rgba.data() + row * stride, stride, dst.rgba.data() + offset);
    }
}

[[nodiscard]] auto DecodeChrome(const CatalogSource& source) {
    using namespace ui_assets;
    constexpr u32 kFontUpload = 0x1e000200u;
    constexpr u32 kFaceUpload = 0x1c080200u;
    constexpr u32 kTextPalette = 0x80033800u;
    constexpr u32 kFramePalette = 0x80033a00u;
    constexpr u32 kFacePalette = 0x80033c00u;
    constexpr u32 kCursorClut = 2u, kCursorX = 204u, kCursorY = 156u, kCursorWidth = 24u, kCursorHeight = 12u;
    constexpr u32 kCorner = 16u, kEdge = 8u, kFar = kCorner + kEdge, kFrame = kFar + kCorner;
    constexpr u32 kIconCount = std::to_underlying(UIArt::StyleColors) - std::to_underlying(UIArt::Icons8);
    constexpr u32 kDarkWeaveClut = 0u, kWindowRow = 240u, kSwatch = 16u;

    const auto first = source.Archive(kFirstArchive);
    const auto font = Texture(first, kFontUpload);
    const auto face_tex = Texture(first, kFaceUpload);
    const auto text = Palette(first, kTextPalette);
    const auto frame_palette = Palette(first, kFramePalette);
    const auto faces = Palette(first, kFacePalette);
    std::vector<RenderImage> art(std::to_underlying(UIArt::Count));
    DecodeMenuChrome(art, source.Archive(kStartArchive), font, text, frame_palette, faces);

    auto frame = Canvas(kFrame, kFrame);
    auto corners = Canvas(2u * kCorner, 2u * kCorner);
    constexpr std::array<std::pair<u32, u32>, 4> kEdgePositions = {
        {{kCorner, 0u}, {kCorner, kFrame - kEdge}, {0u, kCorner}, {kFrame - kEdge, kCorner}}};
    for (u32 i = 0u; i < kEdgePositions.size(); ++i) {
        const auto& corner = art[std::to_underlying(UIArt::FrameCorners) + i];
        Blit(frame, corner, (i % 2u) * kFar, (i / 2u) * kFar);
        Blit(corners, corner, (i % 2u) * kCorner, (i / 2u) * kCorner);
        const auto [x, y] = kEdgePositions[i];
        Blit(frame, art[std::to_underlying(UIArt::FrameEdges) + i], x, y);
    }
    auto icons = Canvas(kIconCount * kEdge, kEdge);
    for (u32 i = 0u; i < kIconCount; ++i) Blit(icons, art[std::to_underlying(UIArt::Icons8) + i], i * kEdge, 0u);

    // Gauge track and panel interior use BOF3 style-0 dark woven swatch (CLUT 0); portraits decode
    // the 7 retail 40x48 character faces directly from first.emi (0x1c080200 with 0x80033a00 row 1
    // or 0x80033c00 row 2 CLUTs via kPartyPortraitAtlas).
    return std::array<RenderImage, kChromeSlots.size()>{
        std::move(frame),
        std::move(corners),
        Region({font, text, kBpp4}, kCursorClut, kCursorX, kCursorY, kCursorWidth, kCursorHeight),
        Region({font, frame_palette, kBpp4}, kDarkWeaveClut, 0u, kWindowRow, kSwatch, kSwatch),
        std::move(art[std::to_underlying(UIArt::FrameEdges)]),
        std::move(icons),
        Region({font, frame_palette, kBpp4}, kDarkWeaveClut, 0u, kWindowRow, kSwatch, kSwatch),
        std::move(art[std::to_underlying(UIArt::MenuBackdrop)]),
        DecodePortrait(face_tex, frame_palette, faces, kPartyPortraitAtlas[0]), // Ryu (young)
        DecodePortrait(face_tex, frame_palette, faces, kPartyPortraitAtlas[1]), // Nina (young)
        DecodePortrait(face_tex, frame_palette, faces, kPartyPortraitAtlas[2]), // Rei
        DecodePortrait(face_tex, frame_palette, faces, kPartyPortraitAtlas[3]), // Teepo
        DecodePortrait(face_tex, frame_palette, faces, kPartyPortraitAtlas[4]), // Momo
        DecodePortrait(face_tex, frame_palette, faces, kPartyPortraitAtlas[5]), // Peco
        DecodePortrait(face_tex, frame_palette, faces, kPartyPortraitAtlas[6]), // Garr
    };
}

Expected<void, Str> AppendChrome(const CatalogSource& source, std::vector<core::cook::RawExtractedAsset>& batch) {
    try {
        const auto images = DecodeChrome(source);
        for (usize i = 0u; i < images.size(); ++i) {
            const auto& image = images[i];
            auto encoded = core::EncodePNG(image.width, image.height, image.rgba);
            if (!encoded) return std::unexpected(encoded.error());
            auto& asset = batch.emplace_back();
            asset.virtual_path = "ui/chrome/" + Str{kChromeSlots[i]} + ".png";
            asset.kind = core::cook::AssetKind::Texture2D;
            asset.mime_or_format = "png";
            asset.width = image.width;
            asset.height = image.height;
            asset.raw_bytes = std::move(*encoded);
            asset.source_hash = core::Sha256Hex(asset.raw_bytes);
        }
    } catch (const std::runtime_error& error) {
        return std::unexpected(Str{"cannot decode UI chrome: "} + error.what());
    }
    return {};
}

} // namespace

Expected<std::vector<DecodedUiAsset>, Str> DecodeUiChromeAssets(const CatalogSource& source) {
    try {
        auto images = DecodeChrome(source);
        std::vector<DecodedUiAsset> out;
        out.reserve(images.size());
        for (usize i = 0u; i < images.size(); ++i) {
            DecodedUiAsset asset{};
            asset.virtual_path = "ui/chrome/" + Str{kChromeSlots[i]} + ".png";
            asset.width = images[i].width;
            asset.height = images[i].height;
            asset.rgba = std::move(images[i].rgba);
            out.push_back(std::move(asset));
        }
        return out;
    } catch (const std::runtime_error& error) {
        return std::unexpected(Str{"cannot decode UI chrome: "} + error.what());
    }
}

DiscAssetExtractor::DiscAssetExtractor(const CatalogSource& source) : m_catalog(source) {}

DiscAssetExtractor::DiscAssetExtractor(const DiscSource& disc, const io::Vfs* overlays) : m_catalog(disc, overlays) {}

std::vector<DiscFileEntry> DiscAssetExtractor::SortedEntries() const {
    auto entries = m_catalog.ListFiles({});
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
    // Equal-length replacements must invalidate the cache, including virtual archive overrides.
    if (HasChromeSources(entries)) {
        try {
            for (const auto path : {kFirstArchive, kStartArchive}) {
                const auto archive = m_catalog.Archive(path);
                for (const auto& entry : archive.entries) {
                    hasher.Update(core::IntToStr(entry.ram_ptr));
                    hasher.Update(kFieldSeparator);
                    hasher.Update(core::IntToStr(entry.file_type));
                    hasher.Update(kFieldSeparator);
                    hasher.Update(core::IntToStr(entry.payload.size()));
                    hasher.Update(kFieldSeparator);
                    hasher.Update(entry.payload);
                }
            }
        } catch (const std::runtime_error& error) {
            return std::unexpected(Str{"cannot fingerprint UI chrome: "} + error.what());
        }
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
        .BeginArray();
    for (const auto slot : kChromeSlots) ui_chrome_w.value(slot);
    ui_chrome_w.EndArray().EndObject();

    std::vector<core::cook::RawExtractedAsset> batch;
    batch.reserve(kManifestCount + kChromeSlots.size());
    batch.push_back(MakeJsonAsset("manifests/field_areas.json", core::cook::AssetKind::DataTable,
                                  BuildEntryManifestJson("field_areas", areas)));
    batch.push_back(MakeJsonAsset("manifests/sprite_palettes.json", core::cook::AssetKind::DataTable,
                                  BuildEntryManifestJson("sprite_palettes", sprites)));
    batch.push_back(MakeJsonAsset("manifests/tables.json", core::cook::AssetKind::DataTable,
                                  BuildEntryManifestJson("tables", tables)));
    batch.push_back(MakeJsonAsset("materials/field_default.json", core::cook::AssetKind::MaterialDesc, mat_w.View()));
    batch.push_back(MakeJsonAsset("ui/chrome/manifest.json", core::cook::AssetKind::DataTable, ui_chrome_w.View()));

    if (HasChromeSources(all_entries)) {
        if (auto result = AppendChrome(m_catalog, batch); !result) return result;
    }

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
