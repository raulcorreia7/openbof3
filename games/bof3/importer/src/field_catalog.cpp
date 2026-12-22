#include <bof3/content/retail/area.hpp>
#include <bof3/content/retail/encounters.hpp>
#include <bof3/content/retail/texture.hpp>
#include <bof3/importer/retail_tables.hpp>
#include <bof3/map_geometry.hpp>

#include "catalog.hpp"
#include "field_tile_bake.hpp"

#include <algorithm>
#include <array>
#include <exception>
#include <stdexcept>
#include <utility>

namespace bof3::importer {
std::vector<MapQuad> decode_map_geometry(const bof3::retail::MapLayout& map, ByteSpan executable,
                                         std::vector<u32>& descriptors);
} // namespace bof3::importer

namespace {

using namespace bof3::importer;
using namespace bof3::importer::field_bake;
using namespace bof3::retail;
using bof3::FieldMap;

FieldTexture decode_terrain(const EmiArchive& archive, ByteSpan executable, FieldMap& area) {
    const auto map = parse_area(entry(archive, usa_addresses.map));
    const auto& layout = map.layout();
    FieldTexture texture{parse_texture(kFieldUpload, entry(archive, kFieldUpload, 3)).image,
                         parse_palette(kFieldPalette, entry(archive, kFieldPalette)).colors};
    area.width = layout.width;
    area.height = layout.height;
    area.decoded_cell_count = static_cast<u32>(layout.cells.size());
    const u16 bg = layout.colors[0];
    const f32 bg_r = static_cast<f32>(bg & 31u) / 31.0f;
    const f32 bg_g = static_cast<f32>((bg >> 5u) & 31u) / 31.0f;
    const f32 bg_b = static_cast<f32>((bg >> 10u) & 31u) / 31.0f;
    area.clear_color = Vec4{bg_r, bg_g, bg_b, 1.0f};
    auto descriptors = layout.descriptors;
    area.geometry = decode_map_geometry(layout, executable, descriptors);
    decode_cell_patches(layout, descriptors, area);
    const auto slots = build_animated_slots(layout, texture, descriptors, area);
    area.atlas_width = kAtlasColumns * kTileSize;
    area.atlas_height = static_cast<u32>((slots.size() + kAtlasColumns - 1u) / kAtlasColumns) * kTileSize;
    area.atlas.resize(usize{area.atlas_width} * area.atlas_height * 4u);
    area.tile_blend.resize(slots.size(), 0u);
    std::vector<u32> colors(slots.size());
    for (usize i = 0u; i < colors.size(); ++i) {
        const u32 desc = slots[i].descriptor;
        const u8 semi = static_cast<u8>((desc >> 15u) & 1u);
        const u8 abr = static_cast<u8>((desc >> 12u) & 3u);
        area.tile_blend[i] = static_cast<u8>(semi | (abr << 1u));
        colors[i] = bake_tile(layout, texture, area, i, slots[i]);
    }

    area.tiles.reserve(layout.tiles.size());
    area.corner_heights.reserve(layout.tiles.size());
    area.cell_flags.reserve(layout.tiles.size());
    area.grid.reserve(layout.tiles.size());
    area.colors.reserve(layout.tiles.size());
    for (const auto& tile : layout.tiles) {
        const auto flags = bof3::decode_cell_code_flags(tile.code);
        area.tiles.push_back(bof3::has_flag(flags, bof3::CellFlags::Blocked) ? 1u : 0u);
        area.cell_flags.push_back(flags);
        area.grid.push_back(tile.grid);
        area.corner_heights.push_back(
            {static_cast<f32>(tile.corners[0]) / 16.0f, static_cast<f32>(tile.corners[1]) / 16.0f,
             static_cast<f32>(tile.corners[2]) / 16.0f, static_cast<f32>(tile.corners[3]) / 16.0f});
        area.colors.push_back(colors.at(tile.grid));
    }
    if (!layout.heights.empty()) {
        area.lifted_corner_heights.reserve(layout.tiles.size());
        for (usize i = 0u; i < layout.tiles.size(); ++i) {
            const i32 lift = i < layout.heights.size() ? static_cast<i8>(std::to_integer<u8>(layout.heights[i])) : 0;
            const auto& tc = layout.tiles[i].corners;
            area.lifted_corner_heights.push_back({static_cast<f32>(static_cast<i8>(tc[0] + lift)) / 16.0f,
                                                  static_cast<f32>(static_cast<i8>(tc[1] + lift)) / 16.0f,
                                                  static_cast<f32>(static_cast<i8>(tc[2] + lift)) / 16.0f,
                                                  static_cast<f32>(static_cast<i8>(tc[3] + lift)) / 16.0f});
        }
    }
    return texture;
}

void decode_units(const EmiArchive& archive, ByteSpan battle, FieldMap& area) {
    const auto block = parse_encounters(entry(archive, usa_addresses.encounters));
    std::array<Opt<u32>, std::tuple_size_v<decltype(block.enemies)>> indices{};
    for (usize i = 0u; i < block.enemies.size(); ++i) {
        const auto& enemy = block.enemies[i];
        if (enemy.hp == 0) continue;
        indices[i] = static_cast<u32>(area.units.size());
        area.units.push_back(decode_enemy(enemy, battle));
    }
    for (usize slot = 0u; slot < block.encounters.size(); ++slot) {
        const auto& encounter = block.encounters[slot];
        std::vector<u32> formation;
        for (u8 index : encounter.enemies) {
            if (index != 255 && indices.at(index)) formation.push_back(*indices[index]);
        }
        // A populated zero-rate group is selected by a script, including repeated enemy slots.
        if (formation.empty()) continue;
        if (encounter.rate == 0) {
            area.scripted_slots.push_back(static_cast<u32>(slot));
            area.scripted_formations.push_back(std::move(formation));
        } else {
            area.formations.push_back(std::move(formation));
            area.formation_weights.push_back(encounter.rate);
        }
    }
}

FieldMap decode_area(const CatalogSource& disc, const DiscFileEntry& file, ByteSpan executable, ByteSpan battle,
                     usize index) {
    const auto archive = read_archive(disc, file.path);
    FieldMap area;
    area.area_id = std::filesystem::path(file.path).stem().string();
    const auto texture = decode_terrain(archive, executable, area);
    decode_units(archive, battle, area);
    area.messages = decode_field_messages(archive, &area.message_choices);
    decode_music_zones(executable, index, area);
    decode_field_actors(archive, executable, index, texture.image, texture.palette, area);
    return area;
}

std::vector<FieldMap> field_catalog(const CatalogSource& disc) {
    auto files = disc.list_files(".emi");
    std::erase_if(files, [](const DiscFileEntry& f) {
        return !std::filesystem::path(f.path).filename().string().starts_with("area");
    });
    if (files.empty()) throw std::runtime_error("no field archives found");
    std::ranges::sort(files, {}, &DiscFileEntry::path);

    const auto battle_archive = read_archive(disc, "bin/battle/battle.emi");
    const auto battle = entry(battle_archive, usa_addresses.modules[0]);
    const auto executable = disc.read_file("slus_004.22");
    if (!executable) throw std::runtime_error(executable.error());
    std::vector<FieldMap> areas(files.size());
    std::vector<std::exception_ptr> errors(files.size());
    core::JobSystem jobs(3);
    jobs.parallel_for(static_cast<u32>(files.size()), 2u, [&](u32 begin, u32 end, u32) {
        for (u32 i = begin; i < end; ++i) {
            try {
                areas[i] = decode_area(disc, files[i], *executable, battle, i);
            } catch (...) {
                errors[i] = std::current_exception();
            }
        }
    });
    for (usize i = 0u; i < files.size(); ++i) {
        if (!errors[i]) continue;
        try {
            std::rethrow_exception(errors[i]);
        } catch (const std::exception& e) {
            throw std::runtime_error(files[i].path + ": " + e.what());
        }
    }
    connect_field_entrances(areas);
    return areas;
}

} // namespace

namespace bof3::importer {
std::vector<bof3::FieldMap> load_areas(const CatalogSource& disc) {
    return field_catalog(disc);
}
} // namespace bof3::importer

extern "C" bool engine_load_areas(const char* source, std::vector<bof3::FieldMap>* areas, core::Str* error) {
    return bof3::importer::load_catalog(source, areas, error, field_catalog);
}
