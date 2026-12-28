#pragma once
#include <bof3/assets/formats/emi.hpp>
#include <bof3/assets/formats/messages.hpp>
#include <bof3/assets/formats/texture.hpp>
#include <bof3/assets/import/importer_abi.h>
#include <bof3/assets/import/retail_adapter.hpp>
#include <bof3/assets/schema/content.hpp>
#include <content/localization/text.hpp>
#include <engine/sim/host_bridge.hpp>

#include "catalog_source.hpp"

#include <stdexcept>

namespace bof3::assets::import {

void LoadSystemMessages(const CatalogSource& disc, GameContent& content);
std::vector<Str> DecodeFieldMessages(const bof3::assets::formats::EmiArchive& archive,
                                     std::vector<std::vector<Str>>* choices = nullptr);
void LoadScores(const CatalogSource& disc, GameContent& content);
void DecodeMusicZones(ByteSpan data, usize area, FieldMap& out);
void DecodeFieldActors(const bof3::assets::formats::EmiArchive& archive, ByteSpan executable, usize index,
                       const bof3::assets::formats::WordGrid& stage_texture, Span<const u16> stage_palette,
                       bof3::FieldMap& area);
void ConnectFieldEntrances(std::vector<bof3::FieldMap>& areas);

void LowerFishingCatalog(const CatalogSource& disc, sim::PrototypeDb& db);
void LowerMinigamesCatalog(const CatalogSource& disc, sim::PrototypeDb& db);
void LoadWorldMap(const CatalogSource& disc, WorldMapContent& map);
void LowerPartyCatalog(const CatalogSource& disc, sim::PrototypeDb& db);
std::vector<bof3::FieldMap> LoadAreas(const CatalogSource& disc);
void BindLazyAreaLoader(const io::Vfs& files, Span<const DiscFileEntry> index, const io::Vfs& overlays,
                        bool has_overlays, bof3::GameContent& content, std::shared_ptr<const DiscSource> reader = {});
[[nodiscard]] bool LoadLazyAreaEncoded(const bof3::GameContent& content, u32 area_index,
                                       std::shared_ptr<const std::vector<byte>>& out_bytes, Str* error = nullptr);
[[nodiscard]] bool ImporterChunkExists(const Bof3ImporterHandle* handle, StrView chunk_path) noexcept;
[[nodiscard]] bool ImporterStatChunk(Bof3ImporterHandle* handle, StrView chunk_path, u64& out_size);
[[nodiscard]] std::vector<Str> ImporterListChunks(const Bof3ImporterHandle* handle, StrView prefix);
std::vector<bof3::Item> LoadItems(const CatalogSource& disc);
std::vector<bof3::Ability> LoadAbilities(const CatalogSource& disc);
std::vector<bof3::Shop> LoadStores(const CatalogSource& disc);
std::vector<sim::RenderImage> LoadArtCatalog(const CatalogSource& disc);

template <class T, class Decode> bool LoadCatalog(const char* source, T* out, Str* error, Decode decode) {
    if (!error) return false;
    error->clear();
    if (!source || !*source || !out) {
        *error = "missing catalog source or destination";
        return false;
    }
    try {
        DiscSource disc;
        const auto opened = disc.Open(source);
        if (!opened) throw std::runtime_error(opened.error());
        *out = decode(disc);
        return true;
    } catch (const std::exception& e) {
        *error = e.what();
        return false;
    }
}

inline ByteSpan FindEntry(const bof3::assets::formats::EmiArchive& archive, u32 address, u16 type = 0) noexcept {
    for (const auto& file : archive.entries) {
        if (file.file_type == type && file.ram_ptr == address) return file.payload;
    }
    return {};
}

inline ByteSpan Entry(const bof3::assets::formats::EmiArchive& archive, u32 address, u16 type = 0) {
    for (const auto& file : archive.entries) {
        if (file.file_type == type && file.ram_ptr == address) return file.payload;
    }
    throw std::runtime_error("missing catalog archive entry");
}

inline constexpr std::array<u8, 32u> kRgb5To8Exact = {
    0u,   8u,   16u,  24u,  32u,  41u,  49u,  57u,  65u,  74u,  82u,  90u,  98u,  106u, 115u, 123u,
    131u, 139u, 148u, 156u, 164u, 172u, 180u, 189u, 197u, 205u, 213u, 222u, 230u, 238u, 246u, 255u,
};

inline void WriteRgb555Rgba(MutByteSpan rgba, usize pixel_offset, u32 color) noexcept {
    constexpr u32 kChannelMask = 31u;
    constexpr u8 kOpaqueAlpha = 255u;
    rgba[pixel_offset + 0u] = static_cast<byte>(kRgb5To8Exact[color & kChannelMask]);
    rgba[pixel_offset + 1u] = static_cast<byte>(kRgb5To8Exact[(color >> 5u) & kChannelMask]);
    rgba[pixel_offset + 2u] = static_cast<byte>(kRgb5To8Exact[(color >> 10u) & kChannelMask]);
    rgba[pixel_offset + 3u] = byte{kOpaqueAlpha};
}

inline Str CatalogName(ByteSpan bytes) {
    constexpr char32_t kAsciiMax = 127;
    const auto text = sdk::l10n::DecodeText(sdk::l10n::TextEncoding::Name, bytes);
    Str name;
    for (const auto& token : text.tokens) {
        const auto* control = std::get_if<sdk::l10n::TextControl>(&token);
        if (control && control->code == sdk::l10n::TextCode::End) break;
        const auto* glyph = std::get_if<char32_t>(&token);
        if (!glyph || *glyph > kAsciiMax) throw std::runtime_error("invalid USA catalog name");
        name.push_back(static_cast<char>(*glyph));
    }
    return name;
}

Str CatalogDescription(const bof3::assets::formats::MessageTable& table, usize slot);
void DescribeItems(const CatalogSource& disc, std::vector<bof3::Item>& items);

} // namespace bof3::assets::import
