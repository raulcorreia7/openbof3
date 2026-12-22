#pragma once
#include <bof3/content.hpp>
#include <bof3/content/retail/emi.hpp>
#include <bof3/content/retail/messages.hpp>
#include <bof3/content/retail/texture.hpp>
#include <bof3/importer/retail_adapter.hpp>
#include <content/localization/text.hpp>
#include <engine/sim/host_bridge.hpp>

#include "catalog_source.hpp"

#include <stdexcept>

namespace bof3::importer {

void load_system_messages(const CatalogSource& disc, GameContent& content);
std::vector<Str> decode_field_messages(const bof3::retail::EmiArchive& archive,
                                       std::vector<std::vector<Str>>* choices = nullptr);
void load_scores(const CatalogSource& disc, GameContent& content);
void decode_music_zones(ByteSpan data, usize area, FieldMap& out);
void decode_field_actors(const bof3::retail::EmiArchive& archive, ByteSpan executable, usize index,
                         const bof3::retail::WordGrid& stage_texture, Span<const u16> stage_palette,
                         bof3::FieldMap& area);
void connect_field_entrances(std::vector<bof3::FieldMap>& areas);

void lower_fishing_catalog(const CatalogSource& disc, sim::PrototypeDb& db);
void lower_minigames_catalog(const CatalogSource& disc, sim::PrototypeDb& db);
void load_world_map(const CatalogSource& disc, WorldMapContent& map);
void lower_party_catalog(const CatalogSource& disc, sim::PrototypeDb& db);
std::vector<bof3::FieldMap> load_areas(const CatalogSource& disc);
std::vector<bof3::Item> load_items(const CatalogSource& disc);
std::vector<bof3::Ability> load_abilities(const CatalogSource& disc);
std::vector<bof3::Shop> load_stores(const CatalogSource& disc);
std::vector<sim::RenderImage> load_art_catalog(const CatalogSource& disc);

template <class T, class Decode> bool load_catalog(const char* source, T* out, Str* error, Decode decode) {
    if (!error) return false;
    error->clear();
    if (!source || !*source || !out) {
        *error = "missing catalog source or destination";
        return false;
    }
    try {
        DiscSource disc;
        const auto opened = disc.open(source);
        if (!opened) throw std::runtime_error(opened.error());
        *out = decode(disc);
        return true;
    } catch (const std::exception& e) {
        *error = e.what();
        return false;
    }
}

inline ByteSpan find_entry(const bof3::retail::EmiArchive& archive, u32 address, u16 type = 0) noexcept {
    for (const auto& file : archive.entries) {
        if (file.file_type == type && file.ram_ptr == address) return file.payload;
    }
    return {};
}

inline ByteSpan entry(const bof3::retail::EmiArchive& archive, u32 address, u16 type = 0) {
    for (const auto& file : archive.entries) {
        if (file.file_type == type && file.ram_ptr == address) return file.payload;
    }
    throw std::runtime_error("missing catalog archive entry");
}

inline void write_rgb555_rgba(MutByteSpan rgba, usize pixel_offset, u32 color) noexcept {
    constexpr u32 kChannelBits = 5u;
    constexpr u32 kChannelMask = 31u;
    constexpr u32 kByteMax = 255u;
    for (u32 k = 0; k < 3u; ++k) {
        rgba[pixel_offset + k] =
            static_cast<byte>(((color >> (k * kChannelBits)) & kChannelMask) * kByteMax / kChannelMask);
    }
    rgba[pixel_offset + 3u] = byte{255};
}

inline Str catalog_name(ByteSpan bytes) {
    using namespace openbof::l10n;
    const auto text = decode_text(TextEncoding::name, bytes);
    Str name;
    for (const auto& token : text.tokens) {
        const auto* control = std::get_if<TextControl>(&token);
        if (control && control->code == TextCode::end) break;
        const auto* glyph = std::get_if<char32_t>(&token);
        if (!glyph || *glyph > 127) throw std::runtime_error("invalid USA catalog name");
        name.push_back(static_cast<char>(*glyph));
    }
    return name;
}

Str catalog_description(const bof3::retail::MessageTable& table, usize slot);
void describe_items(const CatalogSource& disc, std::vector<bof3::Item>& items);

} // namespace bof3::importer
