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
constexpr auto kChromeSlots = std::to_array<StrView>({
    "window_frame_9slice",
    "corner_ornaments",
    "cursor_hand",
    "hp_ap_gauge",
    "dividers",
    "icons_8x8",
    "panel_tile",
    "menu_backdrop",
    "portrait_ryu",
    "portrait_nina",
    "portrait_rei",
    "portrait_teepo",
    "portrait_momo",
    "portrait_peco",
    "portrait_garr",
    "latin",
    "panel_styles",
    "style_colors",
    "dialogue_panel",
    "battle_commands",
    "battle_status",
    "system_menu",
    "camp_cells",
    "wait_marker",
    "text_ink",
});
constexpr u32 kSwatch = 16u;
constexpr u32 kWindowRow = 240u;
constexpr u32 kRgb5Shift = 3u;
// Match the native VRAM renderer's bit replication for dialogue, including alternate glyph palettes.
constexpr auto kDialogueChannels = [] {
    std::array<u8, 32u> channels{};
    for (u32 i = 0u; i < channels.size(); ++i) channels[i] = static_cast<u8>((i << kRgb5Shift) | (i >> 2u));
    return channels;
}();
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
    return path.ends_with(".tim") || path.ends_with(".clt") || path.ends_with(".spr") || path.contains("sprite") ||
           path.contains("char");
}

[[nodiscard]] bool IsTableOrModulePath(StrView path) noexcept {
    return path.ends_with(".bin") || path.ends_with(".dat") || path.ends_with(".ovl") || path.contains("slus_") ||
           path.contains("sles_");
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

// The dialogue tile uses the odd window CLUT and a white GT4 modulator. Only STP texels blend.
[[nodiscard]] RenderImage DialoguePanel(ui_assets::Sheet sheet) {
    constexpr u32 kDialogueClut = 1u;
    constexpr usize kAlpha = ui_assets::kRgbaBytesPerPixel - 1u;
    constexpr u32 kStp = 0x8000u;
    constexpr u32 kWhite = 255u;
    constexpr u32 kNeutral = 128u;
    auto image = Canvas(kSwatch, kSwatch);
    for (u32 y = 0; y < kSwatch; ++y) {
        for (u32 x = 0; x < kSwatch; ++x) {
            const u32 color = sheet.Sample(x, kWindowRow + y, kDialogueClut);
            if (color == 0u) continue;
            // Keep native rendering for palettes mixing opaque and half-blended texels.
            if ((color & kStp) == 0u) return {};
            const usize offset = (y * kSwatch + x) * ui_assets::kRgbaBytesPerPixel;
            for (u32 channel = 0u; channel < kAlpha; ++channel) {
                const u32 value = kDialogueChannels[(color >> (5u * channel)) & 31u];
                image.rgba[offset + channel] =
                    static_cast<byte>(std::min(kWhite, (value * kWhite + kNeutral / 2u) / kNeutral));
            }
            image.rgba[offset + kAlpha] = byte{kWhite};
        }
    }
    return image;
}

// Menu assets retain the source five bits in their high bits. Display them as the VRAM renderer
// does, preserving transparent and opaque alpha and leaving the catalog's own pixels unchanged.
[[nodiscard]] RenderImage MenuVramColors(RenderImage image) {
    for (auto& channel : image.rgba) {
        channel = static_cast<byte>(kDialogueChannels[std::to_integer<u8>(channel) >> kRgb5Shift]);
    }
    return image;
}

// Title choices use START's label sheet. FIRST supplies the large and compact fonts and the hand.
// Preserve the native U coordinate and stack the two text palettes below the choice rows.
[[nodiscard]] auto DecodeSystemMenu(const ui_assets::EmiArchive& start, ui_assets::Sheet font) {
    using namespace ui_assets;
    constexpr u32 kWidth = 256u;
    constexpr u32 kChoices = 32u;
    constexpr u32 kFontTop = 72u;
    constexpr u32 kBand = 96u;
    constexpr u32 kAccent = 2u;
    const auto texture = Texture(start, kLabelUpload);
    const auto palette = Palette(start, kLabelPalette);
    const Sheet labels{texture, palette, kBpp4};
    return Decode<kDialogueChannels>(kWidth, kChoices + 2u * kBand, [&](u32 x, u32 y) {
        if (y < kChoices) return labels.Sample(x, y, kAccent);
        const u32 row = y - kChoices;
        return font.Sample(x, kFontTop + row % kBand, row < kBand ? 0u : kAccent);
    });
}

struct WindowAtlas {
    RenderImage frame, corners, icons;
};

[[nodiscard]] WindowAtlas PackWindowArt(Span<const RenderImage> art) {
    constexpr u32 kCorner = 16u;
    constexpr u32 kEdge = 8u;
    constexpr u32 kFar = kCorner + kEdge;
    constexpr u32 kFrame = kFar + kCorner;
    constexpr u32 kIconCount = std::to_underlying(UIArt::StyleColors) - std::to_underlying(UIArt::Icons8);

    auto frame = Canvas(kFrame, kFrame);
    auto corners = Canvas(2u * kCorner, 2u * kCorner);
    constexpr std::array<std::pair<u32, u32>, 4> kEdgePositions = {
        {{kCorner, 0u}, {kCorner, kFrame - kEdge}, {0u, kCorner}, {kFrame - kEdge, kCorner}},
    };
    for (u32 i = 0u; i < kEdgePositions.size(); ++i) {
        const auto& corner = art[std::to_underlying(UIArt::FrameCorners) + i];
        Blit(frame, corner, (i % 2u) * kFar, (i / 2u) * kFar);
        Blit(corners, corner, (i % 2u) * kCorner, (i / 2u) * kCorner);
        const auto [x, y] = kEdgePositions[i];
        Blit(frame, art[std::to_underlying(UIArt::FrameEdges) + i], x, y);
    }
    auto icons = Canvas(kIconCount * kEdge, kEdge);
    for (u32 i = 0u; i < kIconCount; ++i) Blit(icons, art[std::to_underlying(UIArt::Icons8) + i], i * kEdge, 0u);
    return {std::move(frame), std::move(corners), std::move(icons)};
}

// The two rows of seven command icons and the cursor below them use different texture pages.
[[nodiscard]] RenderImage BattleCommands(ui_assets::Sheet commands, ui_assets::Sheet font) {
    using namespace ui_assets;
    constexpr u32 kIconRows = kCmdCount / kCmdCols * kCmdSize;
    constexpr u32 kCursorHeight = 16u;
    constexpr u32 kCursorX = 56u;
    constexpr u32 kCursorY = 232u;
    constexpr u32 kWidth = 192u;
    return Decode<kDialogueChannels>(kWidth, kIconRows + 2u * kCursorHeight, [&](u32 x, u32 y) -> u16 {
        if (y < kIconRows) {
            return x < kCmdCols * kCmdSize ? commands.Sample(x, y % kCmdSize, kCmdClutBase + y / kCmdSize) : 0u;
        }
        const u32 row = y - kIconRows;
        return font.Sample(kCursorX + x, kCursorY + row % kCursorHeight, kCmdClutBase + row / kCursorHeight);
    });
}

// Half-texel ties can sample either side of a cell. Keep a complete strip
// including its neighbours at the original page UVs for the normal palette.
// Pick the foreground of the same numeral in each text style, excluding its shadow.
RenderImage TextInk(ui_assets::Sheet sheet) {
    constexpr u32 kStyles = 8;
    constexpr u32 kNumeralWidth = 8;
    constexpr u32 kNumeralHeight = 12;
    constexpr u32 kNumeralTop = 72;
    auto ink = Canvas(kStyles, 1);
    for (u32 style = 0; style < kStyles; ++style) {
        const auto numeral = ui_assets::Region(sheet, style, 0, kNumeralTop, kNumeralWidth, kNumeralHeight);
        u32 peak = 0;
        for (usize i = 0; i < numeral.rgba.size(); i += ui_assets::kRgbaBytesPerPixel) {
            const u32 value = static_cast<u32>(numeral.rgba[i]) + static_cast<u32>(numeral.rgba[i + 1]) +
                              static_cast<u32>(numeral.rgba[i + 2]);
            if (value <= peak) continue;
            peak = value;
            std::copy_n(numeral.rgba.data() + i, ui_assets::kRgbaBytesPerPixel,
                        ink.rgba.data() + style * ui_assets::kRgbaBytesPerPixel);
        }
    }
    return ink;
}

[[nodiscard]] RenderImage DialogueLetters(ui_assets::Sheet font) {
    constexpr u32 kPageWidth = 256u;
    constexpr u32 kStrip = 64u;
    constexpr u32 kMutedPalette = 7u;
    return ui_assets::Decode<kDialogueChannels>(kPageWidth, 2u * kStrip, [&](u32 x, u32 y) {
        return font.Sample(x, kStrip + y % kStrip, y < kStrip ? kMutedPalette : 0u);
    });
}

// Each palette band packs both font sizes followed by stat labels and compact digits.
[[nodiscard]] RenderImage BattleStatus(ui_assets::Sheet font) {
    constexpr u32 kWidth = 256u;
    constexpr u32 kPalettes = 8u;
    constexpr u32 kBand = 88u;
    constexpr u32 kFontRows = 80u;
    constexpr u32 kFontTop = 72u;
    constexpr u32 kLabelsTop = 216u;
    // Keep the existing bands stable. The gauge cells below use independent palettes.
    constexpr u32 kGaugeTop = kPalettes * kBand;
    constexpr u32 kCell = 8u;
    constexpr std::array<u32, 3> kGaugeX{128u, 144u, 152u};
    constexpr std::array<u32, 3> kGaugeClut{11u, 14u, 11u};
    return ui_assets::Decode<kDialogueChannels>(kWidth, kGaugeTop + kCell, [&](u32 x, u32 y) -> u16 {
        if (y >= kGaugeTop) {
            const u32 cell = x / kCell;
            if (cell >= kGaugeX.size()) return 0u;
            return font.Sample(kGaugeX[cell] + x % kCell, kLabelsTop + y - kGaugeTop, kGaugeClut[cell]);
        }
        const u32 row = y % kBand;
        return font.Sample(x, row < kFontRows ? kFontTop + row : kLabelsTop + row - kFontRows, y / kBand);
    });
}

// The wait marker uses additive blending only for STP pixels. A mixed palette needs native rendering.
[[nodiscard]] RenderImage WaitMarker(ui_assets::Sheet font) {
    constexpr u32 kSize = 8u;
    constexpr u32 kClut = 12u;
    constexpr u16 kStp = 0x8000u;
    bool visible = false;
    bool opaque = false;
    auto image = ui_assets::Decode<kDialogueChannels>(kSize, kSize, [&](u32 x, u32 y) {
        const auto color = font.Sample(208u + x, 248u + y, kClut);
        visible |= color != 0u;
        opaque |= color != 0u && (color & kStp) == 0u;
        return color;
    });
    if (!visible || opaque) return {};
    return image;
}

// Keep the original icon, badges and digits at their authored positions. The two
// lower rows hold the normal and dimmed price and quantity glyphs.
[[nodiscard]] RenderImage CampCells(ui_assets::Sheet portraits, ui_assets::Sheet font) {
    using ui_assets::Region;
    struct Cell {
        u32 clut, u, v, width, height, x, y;
    };
    constexpr u32 kWidth = 144u;
    constexpr u32 kGlyph = 8u;
    constexpr Cell kIcon{9u, 232u, 208u, kSwatch, kSwatch, 0u, 0u};
    constexpr std::array<Cell, 3> kBadges{{
        {1u, 24u, kWindowRow, 24u, kGlyph, kSwatch, 0u},
        {12u, 216u, 248u, kSwatch, kGlyph, 40u, 0u},
        {0u, 120u, 0u, 96u, kGlyph, kSwatch, kGlyph},
    }};
    constexpr std::array<u32, 2> kPricePalettes{0u, 7u};
    constexpr u32 kPriceU = 80u;
    constexpr u32 kQuantityU = 208u;
    constexpr u32 kPriceWidth = kWidth - kGlyph;
    auto cells = Canvas(kWidth, kSwatch + kGlyph * kPricePalettes.size());
    const auto draw = [&](ui_assets::Sheet sheet, Cell cell) {
        Blit(cells, Region<kDialogueChannels>(sheet, cell.clut, cell.u, cell.v, cell.width, cell.height), cell.x,
             cell.y);
    };
    draw(portraits, kIcon);
    for (const auto& badge : kBadges) draw(font, badge);
    u32 row = kSwatch;
    for (const u32 clut : kPricePalettes) {
        draw(font, {clut, kPriceU, 0u, kPriceWidth, kGlyph, 0u, row});
        draw(font, {clut, kQuantityU, kGlyph, kGlyph, kGlyph, kPriceWidth, row});
        row += kGlyph;
    }
    return cells;
}

[[nodiscard]] auto DecodeChrome(const CatalogSource& source) {
    using namespace ui_assets;
    constexpr u32 kDarkWeaveClut = 0u;

    const auto first = source.Archive(kFirstArchive);
    const auto start = source.Archive(kStartArchive);
    const auto font = Texture(first, kFontUpload);
    const auto face_tex = Texture(first, kFaceUpload);
    const auto commands = Texture(first, kCommandUpload);
    const auto text = Palette(first, kTextPalette);
    const auto frame_palette = Palette(first, kFramePalette);
    const auto faces = Palette(first, kFacePalette);
    const Sheet font_sheet{font, text, kBpp4};
    const Sheet window_sheet{font, frame_palette, kBpp4};
    std::vector<RenderImage> art(std::to_underlying(UIArt::Count));
    DecodeMenuChrome(art, start, font, text, frame_palette, faces);
    auto [frame, corners, icons] = PackWindowArt(art);
    const auto& [ryu, nina, rei, teepo, momo, peco, garr] = kPartyPortraitAtlas;
    const auto portrait = [&](PortraitAtlasEntry entry) {
        return MenuVramColors(DecodePortrait(face_tex, frame_palette, faces, entry));
    };
    // Both the gauge track and the panel interior use the style-0 dark woven swatch.
    auto weave = Region(window_sheet, kDarkWeaveClut, 0u, kWindowRow, kSwatch, kSwatch);
    std::array images{
        std::move(frame),
        std::move(corners),
        Region<kDialogueChannels>(font_sheet, kCursor.clut, kCursor.x, kCursor.y, kCursor.w, kCursor.h),
        weave,
        std::move(art[std::to_underlying(UIArt::FrameEdges)]),
        MenuVramColors(std::move(icons)),
        std::move(weave),
        MenuVramColors(std::move(art[std::to_underlying(UIArt::MenuBackdrop)])),
        portrait(ryu),
        portrait(nina),
        portrait(rei),
        portrait(teepo),
        portrait(momo),
        portrait(peco),
        portrait(garr),
        DialogueLetters(font_sheet),
        std::move(art[std::to_underlying(UIArt::Window)]),
        std::move(art[std::to_underlying(UIArt::StyleColors)]),
        DialoguePanel(window_sheet),
        BattleCommands({commands, text, kBpp4}, font_sheet),
        BattleStatus(font_sheet),
        DecodeSystemMenu(start, font_sheet),
        CampCells({face_tex, text, kBpp4}, font_sheet),
        WaitMarker(font_sheet),
        TextInk(font_sheet),
    };
    static_assert(images.size() == kChromeSlots.size());
    return images;
}

Expected<void, Str> AppendChrome(const CatalogSource& source, std::vector<core::cook::RawExtractedAsset>& batch) {
    auto images = DecodeUiChromeAssets(source);
    if (!images) return std::unexpected(std::move(images.error()));
    for (auto& image : *images) {
        auto encoded = core::EncodePNG(image.width, image.height, image.rgba);
        if (!encoded) return std::unexpected(encoded.error());
        auto& asset = batch.emplace_back();
        asset.virtual_path = std::move(image.virtual_path);
        asset.kind = core::cook::AssetKind::Texture2D;
        asset.mime_or_format = "png";
        asset.width = image.width;
        asset.height = image.height;
        asset.raw_bytes = std::move(*encoded);
        asset.source_hash = core::Sha256Hex(asset.raw_bytes);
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
            if (images[i].rgba.empty()) continue;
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
