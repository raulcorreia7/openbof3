#include <bof3/compat/cell.hpp>
#include <bof3/legacy/retail_tables.hpp>
#include <bof3/legacy/script_lowerer.hpp>
#include <content/retail/area.hpp>
#include <content/retail/encounters.hpp>
#include <content/retail/texture.hpp>

#include "catalog.hpp"

#include <algorithm>
#include <array>
#include <exception>
#include <limits>
#include <stdexcept>
#include <unordered_map>
#include <utility>

namespace bof3::legacy {
std::vector<MapQuad> decode_map_geometry(const content::retail::MapLayout& map, ByteSpan executable,
                                         std::vector<u32>& descriptors);
} // namespace bof3::legacy

namespace {

using namespace bof3::legacy;
using namespace content::retail;
using bof3::FieldMap;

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

// Texture pages span 128 words. SLUS +0xc2830 uses horizontal positions
// measured in eight-bit texels and vertical positions measured in rows.
struct TextureCopy {
    u32 x = 0, y = 0, width = 0, height = 0;
    u32 source_x = 0, source_y = 0;

    bool touches(const MapLayout& map, u32 descriptor) const {
        if (!descriptor) return false;
        const u32 bank = (descriptor >> 28u) & 3u;
        const u32 pixels = descriptor >> 31u ? 4u : 2u;
        const auto quad = tile_uv(map.banks[bank], descriptor);
        const auto [left, right] = std::ranges::minmax(quad, {}, &MapUv::u);
        const auto [top, bottom] = std::ranges::minmax(quad, {}, &MapUv::v);
        return bank * 128 + left.u / pixels < x + width && bank * 128 + right.u / pixels >= x && top.v < y + height &&
               bottom.v >= y;
    }
};

struct AtlasSlot {
    u32 descriptor;
    TextureCopy copy{};
};

TextureCopy texture_copy(const WordGrid& image, u32 target, u32 source) {
    const TextureCopy copy{((target >> 20u) & 15u) * 128 + ((target >> 8u) & 255u) / 2,
                           target & 255u,
                           source >> 24u,
                           ((source >> 16u) & 255u) + 1,
                           ((target >> 16u) & 15u) * 128 + ((source >> 8u) & 255u) / 2,
                           source & 255u};
    if (std::max(copy.x, copy.source_x) + copy.width > image.width ||
        std::max(copy.y, copy.source_y) + copy.height > image.height)
        throw std::runtime_error("field animation outside texture upload");
    return copy;
}

// SLUS +0xc2830..0xc293c chooses the first inclusive cutoff at or after
// the current phase. Repeated source frames reuse the same atlas slot.
std::vector<AtlasSlot> animated_slots(const MapLayout& map, const WordGrid& image, const std::vector<u32>& descriptors,
                                      FieldMap& area) {
    std::vector<AtlasSlot> slots;
    slots.reserve(descriptors.size());
    for (const auto desc : descriptors) slots.push_back({desc});
    for (const auto& command : map.lists[1]) {
        if (command.opcode != 0x82) continue;
        const auto& words = command.operands;
        const u32 period = (command.head & 255u) + 1;
        if (words.size() < 3 || words.size() % 2 == 0 || (words[words.size() - 2] >> 24u) + 1 != period)
            throw std::runtime_error("invalid field animation sequence");
        const auto gate = static_cast<u16>(words[0]);
        std::vector<TextureCopy> copies;
        for (usize i = 1; i < words.size(); i += 2) {
            if (i > 1 && (words[i] >> 24u) <= (words[i - 2] >> 24u))
                throw std::runtime_error("unordered field animation cutoffs");
            copies.push_back(texture_copy(image, words[i], words[i + 1]));
        }
        std::unordered_map<u64, u32> sources;
        for (u32 slot = 0; slot < descriptors.size(); ++slot) {
            const u32 desc = descriptors[slot];
            if (!copies.front().touches(map, desc)) continue;
            bof3::TileAnimation animation{slot, period, {}, gate};
            animation.frames.reserve(copies.size());
            for (usize i = 0; i < copies.size(); ++i) {
                const auto& copy = copies[i];
                const u64 key = (u64{desc} << 32u) | (copy.source_y * image.width + copy.source_x);
                const u32 cutoff = words[1 + 2 * i] >> 24u;
                if (i == 0 && gate == 0x4001) {
                    slots[slot].copy = copy;
                    sources.try_emplace(key, slot);
                    animation.frames.emplace_back(cutoff, slot);
                    continue;
                }
                const auto [it, inserted] = sources.try_emplace(key, static_cast<u32>(slots.size()));
                if (inserted) {
                    // Keep the expanded atlas within the grid's 16-bit slot range.
                    if (slots.size() > std::numeric_limits<u16>::max())
                        throw std::runtime_error("field animation atlas exceeds grid range");
                    slots.push_back({desc, copy});
                }
                animation.frames.emplace_back(cutoff, it->second);
            }
            area.animations.push_back(std::move(animation));
        }
    }
    return slots;
}

struct FieldTexture {
    WordGrid image;
    std::vector<u16> palette;

    u16 sample(u32 bank, u32 clut, MapUv uv, bool indexed4, const TextureCopy& copy) const {
        // SLUS +0xbf580 and +0xbf78c select 4-bit textures with bit 31.
        // Their sixteen-color palettes share the first 256-color row.
        const u32 pixels = indexed4 ? 4u : 2u;
        const u32 colors = indexed4 ? 16u : 256u;
        u32 x = bank * 128 + uv.u / pixels;
        u32 y = uv.v;
        // The disc never copies from a region written by another command.
        if (x >= copy.x && x < copy.x + copy.width && y >= copy.y && y < copy.y + copy.height) {
            x = copy.source_x + (x - copy.x);
            y = copy.source_y + (y - copy.y);
        }
        const u32 offset = y * image.width + x;
        const u32 word = image.words.at(offset);
        const u32 index = (word >> ((uv.u % pixels) * (16u / pixels))) & (colors - 1u);
        return palette.at(clut * colors + index);
    }
};

// Bake once at load time. The host needs only RGBA8 and the grid of atlas slots.
u32 bake_tile(const MapLayout& map, const FieldTexture& texture, FieldMap& area, usize slot, const AtlasSlot& source) {
    const u32 desc = source.descriptor;
    if (desc == 0) return 0;
    const u32 bank = (desc >> 28u) & 3u;
    const u32 clut = (desc >> 24u) & 15u;
    const bool indexed4 = (desc & 0x80000000u) != 0;
    const u32 light = (desc >> 16u) & 0xf8u;
    const auto quad = tile_uv(map.banks[bank], desc);
    const usize start = ((slot / atlas_columns) * area.atlas_width + slot % atlas_columns) * tile_size;
    std::array<u32, 3> sum{};
    u32 count = 0;
    for (u32 y = 0; y < tile_size; ++y) {
        for (u32 x = 0; x < tile_size; ++x) {
            const u16 color = texture.sample(bank, clut, texel(quad, desc >> 16u, x, y), indexed4, source.copy);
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

void decode_terrain(const EmiArchive& archive, ByteSpan executable, FieldMap& area) {
    const auto map = parse_area(entry(archive, usa_addresses.map));
    const auto& layout = map.layout();
    FieldTexture texture{parse_texture(field_upload, entry(archive, field_upload, 3)).image,
                         parse_palette(field_palette, entry(archive, field_palette)).colors};
    area.width = layout.width;
    area.height = layout.height;
    area.decoded_cell_count = static_cast<u32>(layout.cells.size());
    auto descriptors = layout.descriptors;
    area.geometry = decode_map_geometry(layout, executable, descriptors);
    const auto slots = animated_slots(layout, texture.image, descriptors, area);
    area.atlas_width = atlas_columns * tile_size;
    area.atlas_height = static_cast<u32>((slots.size() + atlas_columns - 1) / atlas_columns) * tile_size;
    area.atlas.resize(usize{area.atlas_width} * area.atlas_height * 4);
    std::vector<u32> colors(slots.size());
    for (usize i = 0; i < colors.size(); ++i) colors[i] = bake_tile(layout, texture, area, i, slots[i]);

    area.tiles.reserve(layout.tiles.size());
    area.corners.reserve(layout.tiles.size());
    area.heights.reserve(layout.heights.size());
    area.codes.reserve(layout.tiles.size());
    area.grid.reserve(layout.tiles.size());
    area.colors.reserve(layout.tiles.size());
    for (const auto& tile : layout.tiles) {
        area.tiles.push_back(bof3::compat::cell_is_blocked(tile.code) ? 1u : 0u);
        area.codes.push_back(tile.code);
        area.grid.push_back(tile.grid);
        area.corners.push_back(tile.corners);
        area.colors.push_back(colors.at(tile.grid));
    }
    for (const auto raw : layout.heights) {
        area.heights.push_back(static_cast<i8>(std::to_integer<u8>(raw)));
    }
}

void decode_units(const EmiArchive& archive, ByteSpan battle, FieldMap& area) {
    const auto block = parse_encounters(entry(archive, usa_addresses.encounters));
    std::array<Opt<u32>, std::tuple_size_v<decltype(block.enemies)>> indices{};
    for (usize i = 0; i < block.enemies.size(); ++i) {
        const auto& enemy = block.enemies[i];
        if (enemy.hp == 0) continue;
        indices[i] = static_cast<u32>(area.units.size());
        area.units.push_back(decode_enemy(enemy, battle));
    }
    for (usize slot = 0; slot < block.encounters.size(); ++slot) {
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
        }
    }
}

FieldMap decode_area(const DiscCueReader& disc, const DiscFileEntry& file, ByteSpan executable, ByteSpan battle,
                     usize index) {
    const auto archive = read_archive(disc, file.path);
    FieldMap area;
    area.area_id = std::filesystem::path(file.path).stem().string();
    decode_terrain(archive, executable, area);
    decode_units(archive, battle, area);
    area.messages = decode_field_messages(archive, &area.message_choices);
    decode_music_zones(executable, index, area);
    decode_field_actors(archive, executable, index, area);
    return area;
}

std::vector<FieldMap> field_catalog(const DiscCueReader& disc) {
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
    engine::core::JobSystem jobs(3);
    jobs.parallel_for(static_cast<u32>(files.size()), 2u, [&](u32 begin, u32 end, u32) {
        for (u32 i = begin; i < end; ++i) {
            try {
                areas[i] = decode_area(disc, files[i], *executable, battle, i);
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
    connect_field_entrances(areas);
    return areas;
}

} // namespace

extern "C" bool engine_load_areas(const char* source, std::vector<bof3::FieldMap>* areas, engine::core::Str* error) {
    return bof3::legacy::load_catalog(source, areas, error, field_catalog);
}
