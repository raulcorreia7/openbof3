#include <content/retail/area.hpp>
#include <content/retail/encounters.hpp>
#include <content/retail/texture.hpp>

#include "catalog.hpp"

#include <algorithm>
#include <array>
#include <exception>
#include <stdexcept>
#include <utility>

namespace {

using namespace bof3::legacy;
using namespace content::retail;
using engine::sim::AreaGridPayload;

constexpr u32 field_upload = 0x0a081000;
constexpr u32 field_palette = 0x80033e00;
constexpr u32 tile_size = 16;
constexpr u32 atlas_columns = 32;

using TextureQuad = std::array<MapUv, 4>;

// The low byte selects a regular 16x16 tile, a variable rectangle or a freeform quad.
TextureQuad tile_uv(const MapBank& bank, u32 descriptor) {
    const u32 index = descriptor & 255u;
    if ((descriptor & 0x800u) != 0) return bank.quads.at(index);

    MapRect rect{static_cast<u8>((index % 16u) * tile_size), static_cast<u8>((index / 16u) * tile_size), 15, 15};
    if ((descriptor & 0x100u) != 0) rect = bank.rectangles.at(index);
    const auto right = static_cast<u8>(rect.u + rect.du);
    const auto bottom = static_cast<u8>(rect.v + rect.dv);
    return {{{rect.u, rect.v}, {right, rect.v}, {rect.u, bottom}, {right, bottom}}};
}

MapUv texel(const TextureQuad& quad, u32 orientation, u32 x, u32 y) {
    constexpr u32 edge = tile_size - 1;
    if ((orientation & 1u) != 0) x = edge - x;
    if ((orientation & 2u) != 0) y = edge - y;
    if ((orientation & 4u) != 0) {
        std::swap(x, y);
        y = edge - y;
    }
    const auto sample = [x, y](u32 a, u32 b, u32 c, u32 d) {
        constexpr u32 scale = edge * edge;
        const u32 top = a * (edge - x) + b * x;
        const u32 bottom = c * (edge - x) + d * x;
        return static_cast<u8>((top * (edge - y) + bottom * y + scale / 2) / scale);
    };
    return {sample(quad[0].u, quad[1].u, quad[2].u, quad[3].u), sample(quad[0].v, quad[1].v, quad[2].v, quad[3].v)};
}

struct FieldTexture {
    WordGrid image;
    std::vector<u16> palette;

    u16 sample(u32 bank, u32 clut, MapUv uv) const {
        // Each upload word contains two adjacent 8-bit indices.
        const u32 offset = u32{uv.v} * image.width + bank * 128 + uv.u / 2u;
        const u32 word = image.words.at(offset);
        const u32 index = (word >> ((uv.u & 1u) * 8u)) & 255u;
        return palette.at(clut * 256 + index);
    }
};

// Bake once at load time. The host needs only RGBA8 and the grid of atlas slots.
u32 bake_tile(const MapLayout& map, const FieldTexture& texture, AreaGridPayload& area, usize slot) {
    const u32 desc = map.descriptors[slot];
    if (desc == 0) return 0;
    const u32 bank = (desc >> 28u) & 3u;
    const u32 clut = (desc >> 24u) & 15u;
    const u32 light = (desc >> 16u) & 0xf8u;
    const auto quad = tile_uv(map.banks[bank], desc);
    const usize start = ((slot / atlas_columns) * area.atlas_width + slot % atlas_columns) * tile_size;
    std::array<u32, 3> sum{};
    u32 count = 0;
    for (u32 y = 0; y < tile_size; ++y) {
        for (u32 x = 0; x < tile_size; ++x) {
            const u16 color = texture.sample(bank, clut, texel(quad, desc >> 16u, x, y));
            if (color == 0) continue;
            const usize pixel = (start + y * area.atlas_width + x) * 4;
            for (u32 k = 0; k < 3; ++k) {
                const u32 channel = (u32{color} >> (k * 5)) & 31u;
                const u32 value = std::min(255u, (channel * 255 * light) / (31u * 128u));
                area.atlas[pixel + k] = static_cast<byte>(value);
                sum[k] += value;
            }
            area.atlas[pixel + 3] = byte{255};
            ++count;
        }
    }
    if (count == 0) return 0;
    return 0xff000000u | (sum[0] / count) | ((sum[1] / count) << 8u) | ((sum[2] / count) << 16u);
}

// Animated surfaces start with empty atlas slots. The first pair after the
// control word of each 0x82 command gives the VRAM copy for the initial frame.
void load_initial_frames(WordGrid& image, const MapLayout& map) {
    for (const auto& command : map.lists[1]) {
        if (command.opcode != 0x82) continue;
        const u32 target = command.operands.at(1);
        const u32 source = command.operands.at(2);
        // Texture pages span 128 words. Horizontal locations use 8-bit texels.
        const u32 target_x = ((target >> 20u) & 15u) * 128 + ((target >> 8u) & 255u) / 2;
        const u32 source_x = ((target >> 16u) & 15u) * 128 + ((source >> 8u) & 255u) / 2;
        const u32 target_y = target & 255u;
        const u32 source_y = source & 255u;
        const u32 width = source >> 24u;
        const u32 height = ((source >> 16u) & 255u) + 1;
        if (std::max(source_x, target_x) + width > image.width || std::max(source_y, target_y) + height > image.height)
            throw std::runtime_error("field animation outside texture upload");
        std::vector<u16> frame(usize{width} * height);
        for (u32 i = 0; i < height; ++i)
            std::copy_n(image.words.begin() + (source_y + i) * image.width + source_x, width,
                        frame.begin() + i * width);
        for (u32 i = 0; i < height; ++i)
            std::copy_n(frame.begin() + i * width, width,
                        image.words.begin() + (target_y + i) * image.width + target_x);
    }
}

void decode_terrain(const EmiArchive& archive, AreaGridPayload& area) {
    const auto map = parse_area(entry(archive, usa_addresses.map));
    const auto& layout = map.layout();
    FieldTexture texture{parse_texture(field_upload, entry(archive, field_upload, 3)).image,
                         parse_palette(field_palette, entry(archive, field_palette)).colors};
    load_initial_frames(texture.image, layout);
    area.width = layout.width;
    area.height = layout.height;
    area.decoded_cell_count = static_cast<u32>(layout.cells.size());
    area.atlas_width = atlas_columns * tile_size;
    area.atlas_height = static_cast<u32>((layout.descriptors.size() + atlas_columns - 1) / atlas_columns) * tile_size;
    area.atlas.resize(usize{area.atlas_width} * area.atlas_height * 4);
    std::vector<u32> colors(layout.descriptors.size());
    for (usize i = 0; i < colors.size(); ++i) colors[i] = bake_tile(layout, texture, area, i);

    area.tiles.reserve(layout.tiles.size());
    area.corners.reserve(layout.tiles.size());
    area.codes.reserve(layout.tiles.size());
    area.grid.reserve(layout.tiles.size());
    area.colors.reserve(layout.tiles.size());
    for (const auto& tile : layout.tiles) {
        // Only ordinary ground is freely traversable. Preserve special movement codes for the game.
        area.tiles.push_back(tile.code == 0 ? 0u : 1u);
        area.codes.push_back(tile.code);
        area.grid.push_back(tile.grid);
        area.corners.push_back(tile.corners);
        area.colors.push_back(colors.at(tile.grid));
    }
}

void decode_units(const EmiArchive& archive, AreaGridPayload& area) {
    const auto block = parse_encounters(entry(archive, usa_addresses.encounters));
    std::array<Opt<u32>, std::tuple_size_v<decltype(block.enemies)>> indices{};
    for (usize i = 0; i < block.enemies.size(); ++i) {
        const auto& enemy = block.enemies[i];
        if (enemy.hp == 0) continue;
        indices[i] = static_cast<u32>(area.units.size());
        auto name = catalog_name(std::as_bytes(std::span{enemy.name}));
        area.units.push_back({std::move(name), enemy.id, enemy.hp, enemy.power, enemy.defense, enemy.agility,
                              enemy.experience, enemy.zenny});
    }
    for (const auto& encounter : block.encounters) {
        if (encounter.rate == 0) continue;
        std::vector<u32> formation;
        for (u8 index : encounter.enemies) {
            if (index != 255 && indices.at(index)) formation.push_back(*indices[index]);
        }
        if (!formation.empty()) area.formations.push_back(std::move(formation));
    }
}

AreaGridPayload decode_area(const DiscCueReader& disc, const DiscFileEntry& file) {
    const auto archive = read_archive(disc, file.path);
    AreaGridPayload area;
    area.area_id = std::filesystem::path(file.path).stem().string();
    decode_terrain(archive, area);
    decode_units(archive, area);
    return area;
}

std::vector<AreaGridPayload> field_catalog(const DiscCueReader& disc) {
    auto files = disc.list_files(".emi");
    std::erase_if(files, [](const DiscFileEntry& f) {
        return !std::filesystem::path(f.path).filename().string().starts_with("area");
    });
    if (files.empty()) throw std::runtime_error("no field archives found");
    std::ranges::sort(files, {}, &DiscFileEntry::path);

    std::vector<AreaGridPayload> areas(files.size());
    std::vector<std::exception_ptr> errors(files.size());
    engine::core::JobSystem jobs(3);
    jobs.parallel_for(static_cast<u32>(files.size()), 2u, [&](u32 begin, u32 end, u32) {
        for (u32 i = begin; i < end; ++i) {
            try {
                areas[i] = decode_area(disc, files[i]);
            } catch (...) {
                errors[i] = std::current_exception();
            }
        }
    });
    for (usize i = 0; i < files.size(); ++i) {
        if (!errors[i]) continue;
        try {
            std::rethrow_exception(errors[i]);
        } catch (const std::exception& e) {
            throw std::runtime_error(files[i].path + ": " + e.what());
        }
    }
    return areas;
}

} // namespace

extern "C" bool engine_load_areas(const char* source, std::vector<engine::sim::AreaGridPayload>* areas,
                                  engine::core::Str* error) {
    return bof3::legacy::load_catalog(source, areas, error, field_catalog);
}
