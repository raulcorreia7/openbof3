#pragma once
#include <bof3/content.hpp>
#include <bof3/legacy/retail_adapter.hpp>
#include <content/localization/text.hpp>
#include <content/retail/emi.hpp>
#include <content/retail/messages.hpp>
#include <content/retail/texture.hpp>
#include <engine/sim/host_bridge.hpp>

#include <stdexcept>

namespace bof3::legacy {

void load_system_messages(const DiscCueReader& disc, GameContent& content);
std::vector<Str> decode_field_messages(const content::retail::EmiArchive& archive,
                                       std::vector<std::vector<Str>>* choices = nullptr);
void load_scores(const DiscCueReader& disc, GameContent& content);
void decode_music_zones(ByteSpan data, usize area, FieldMap& out);
void decode_field_actors(const content::retail::EmiArchive& archive, ByteSpan executable, usize index,
                         const content::retail::WordGrid& stage_texture, Span<const u16> stage_palette,
                         bof3::FieldMap& area);
void connect_field_entrances(std::vector<bof3::FieldMap>& areas);

void lower_fishing_catalog(const DiscCueReader& disc, engine::sim::PrototypeDb& db);
void lower_minigames_catalog(const DiscCueReader& disc, engine::sim::PrototypeDb& db);
void load_world_map(const DiscCueReader& disc, WorldMapContent& map);
void lower_party_catalog(const DiscCueReader& disc, engine::sim::PrototypeDb& db);
std::vector<bof3::FieldMap> load_areas(const DiscCueReader& disc);
std::vector<bof3::Item> load_items(const DiscCueReader& disc);
std::vector<bof3::Ability> load_abilities(const DiscCueReader& disc);
std::vector<bof3::Shop> load_stores(const DiscCueReader& disc);
std::vector<engine::sim::RenderImage> load_art_catalog(const DiscCueReader& disc);

template <class T, class Decode> bool load_catalog(const char* source, T* out, Str* error, Decode decode) {
    if (!error) return false;
    error->clear();
    if (!source || !*source || !out) {
        *error = "missing catalog source or destination";
        return false;
    }
    try {
        DiscCueReader disc;
        const auto opened = disc.open(source);
        if (!opened) throw std::runtime_error(opened.error());
        *out = decode(disc);
        return true;
    } catch (const std::exception& e) {
        *error = e.what();
        return false;
    }
}

inline content::retail::EmiArchive read_archive(const DiscCueReader& disc, StrView path) {
    const auto raw = disc.read_file(path);
    if (!raw) throw std::runtime_error(raw.error());
    return content::retail::parse_emi(*raw);
}

inline ByteSpan entry(const content::retail::EmiArchive& archive, u32 address, u16 type = 0) {
    for (const auto& file : archive.entries) {
        if (file.file_type == type && file.ram_ptr == address) return file.payload;
    }
    throw std::runtime_error("missing catalog archive entry");
}

inline Str catalog_name(ByteSpan bytes) {
    using namespace content::localization;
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

Str catalog_description(const content::retail::MessageTable& table, usize slot);
void describe_items(const DiscCueReader& disc, std::vector<bof3::Item>& items);

} // namespace bof3::legacy
