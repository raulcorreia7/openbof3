#include <content/retail/actors.hpp>
#include <content/retail/addresses.hpp>
#include <content/retail/packed_sprite.hpp>
#include <content/retail/script.hpp>
#include <content/retail/texture.hpp>

#include "catalog.hpp"

#include <algorithm>
#include <array>
#include <limits>

namespace {

using namespace bof3::legacy;
using namespace content::retail;
using engine::sim::RenderImage;

struct FrameBounds {
    i32 left = std::numeric_limits<i32>::max();
    i32 top = std::numeric_limits<i32>::max();
    i32 right = std::numeric_limits<i32>::min();
    i32 bottom = std::numeric_limits<i32>::min();
};

i32 cell_width(SpriteCell cell) {
    return 8 * (1 + static_cast<i32>(cell.size_flags & 3u));
}

i32 cell_height(SpriteCell cell) {
    return 8 * (1 + static_cast<i32>((u32{cell.size_flags} >> 2u) & 3u));
}

// Storage type 1 packs three 5-bit palette indices in each little-endian word.
u32 color_index(const SpriteSheet& sheet, usize x, usize y) {
    const usize width = usize{sheet.width_words} * 2;
    if (sheet.storage != 1 || x >= width || y >= sheet.height) throw std::runtime_error("invalid party image cell");
    const usize pixel = y * width + x;
    const usize offset = pixel / 3 * 2;
    const u32 word =
        std::to_integer<u32>(sheet.body.at(offset)) | (std::to_integer<u32>(sheet.body.at(offset + 1)) << 8u);
    return (word >> ((pixel % 3) * 5)) & 31u;
}

void paint_cell(RenderImage& image, const auto& sample, const FrameBounds& bounds, SpriteCell cell, bool mirror) {
    const auto width = static_cast<u32>(cell_width(cell));
    const auto height = static_cast<u32>(cell_height(cell));
    const auto left = static_cast<u32>(cell.x - bounds.left);
    const auto top = static_cast<u32>(cell.y - bounds.top);
    for (u32 y = 0; y < height; ++y) {
        for (u32 x = 0; x < width; ++x) {
            const u32 color = sample(cell.u + x, cell.v + y);
            if (color == 0) continue;
            const u32 local = (cell.size_flags & 128u) != 0 ? width - 1 - x : x;
            const u32 col = left + local;
            const usize row = top + y;
            const usize pixel = (row * image.width + (mirror ? image.width - 1 - col : col)) * 4;
            for (u32 k = 0; k < 3; ++k)
                image.rgba[pixel + k] = static_cast<byte>(((color >> (k * 5)) & 31u) * 255 / 31);
            image.rgba[pixel + 3] = byte{255};
        }
    }
}

RenderImage composite(Span<const SpriteCell> cells, bool mirror, const auto& sample) {
    if (cells.empty()) throw std::runtime_error("missing party sprite frame");
    FrameBounds bounds;
    for (const auto cell : cells) {
        bounds.left = std::min<i32>(bounds.left, cell.x);
        bounds.top = std::min<i32>(bounds.top, cell.y);
        bounds.right = std::max(bounds.right, cell.x + cell_width(cell));
        bounds.bottom = std::max(bounds.bottom, cell.y + cell_height(cell));
    }
    RenderImage image{};
    image.width = static_cast<u32>(bounds.right - bounds.left);
    image.height = static_cast<u32>(bounds.bottom - bounds.top);
    image.rgba.resize(usize{image.width} * image.height * 4);
    for (const auto cell : cells) paint_cell(image, sample, bounds, cell, mirror);
    return image;
}

RenderImage pose(const SpriteSection& section, usize record, usize frame, bool reverse = false) {
    const auto action = section.records.at(record);
    const auto& sheet = section.sheets.at(action.sheet);
    const auto& clip = section.animations.at(section.animation_slots.at(action.animation));
    const auto& cells = clip.frames.at(frame);
    const auto& palette = section.palettes.at(0);
    return composite(cells, (action.mirror != 0) != reverse,
                     [&](u32 x, u32 y) { return palette[color_index(sheet, x, y)]; });
}

void add_service_actors(const DiscCueReader& disc, std::vector<RenderImage>& result) {
    constexpr u32 upload = 0x0e001000;
    constexpr u32 palette = 0x80035800;
    const auto archive = read_archive(disc, "bin/world00/area000.emi");
    const auto table = parse_actors(entry(archive, usa_addresses.actors));
    const auto scripts = parse_script(entry(archive, usa_addresses.area_script));
    table.validate_sections(scripts.sections().size());
    const auto texture = parse_texture(upload, entry(archive, upload, 3));
    const auto colors = parse_palette(palette, entry(archive, palette));
    const auto sprite = [&](u16 id) {
        const auto actor = std::ranges::find(table.actors, id, &ActorDefinition::id);
        if (actor == table.actors.end() || actor->texture_mode != 2 || actor->texture_page < 7 ||
            actor->clut_select < 128)
            throw std::runtime_error("invalid service actor");
        const auto& section = scripts.sections()[actor->script_section];
        const auto& clip = section.records.at(section.slots.at(1));
        if (!clip) throw std::runtime_error("missing service actor pose");
        const u32 base_x = (u32{actor->texture_page} - 7) * 64;
        const u32 base_color = (u32{actor->clut_select} - 128) * 32;
        return composite(clip->frames.at(0), true, [&](u32 x, u32 y) {
            const u32 offset = (y + actor->texture_v) * texture.image.width + base_x + x / 2;
            const u32 word = texture.image.words.at(offset);
            const u32 index = (word >> ((x & 1u) * 8u)) & 255u;
            return colors.colors.at(base_color + index);
        });
    };
    // These area000 villagers fill the interactive slice's shop and inn roles.
    result.at(7) = sprite(513);
    result.at(8) = sprite(156);
}

std::vector<RenderImage> party_sprites(const DiscCueReader& disc) {
    // Records 6 and 14 face left. Use the same orientation for standing and walking.
    constexpr usize stride = 9;
    std::vector<RenderImage> result(stride * 3);
    const auto assign = [&](StrView path, std::array<Opt<usize>, 3> positions) {
        const auto archive = read_archive(disc, path);
        const auto packed = parse_packed_sprite(entry(archive, usa_addresses.sprite_magic, 1));
        const auto parts = packed.sprite().sections();
        if (parts.size() != positions.size()) throw std::runtime_error("invalid party sprite group");
        for (usize i = 0; i < parts.size(); ++i) {
            if (!positions[i]) continue;
            const usize slot = *positions[i];
            // Some groups end their record directory early. Mirror the opposite walk in that case.
            const bool reverse = parts[i].records.size() <= 14;
            const usize walk = reverse ? 10 : 14;
            try {
                result[slot] = pose(parts[i], 6, 0);
                result[stride + slot] = pose(parts[i], walk, 2, reverse);
                result[2 * stride + slot] = pose(parts[i], walk, 4, reverse);
            } catch (const std::exception& e) {
                throw std::runtime_error(Str(path) + " section " + std::to_string(i) + ": " + e.what());
            }
        }
    };
    assign("bin/plchar/pl012.emi", {0, 1, 6});            // Ryu, Nina, Garr
    assign("bin/plchar/pl034.emi", {std::nullopt, 3, 2}); // Teepo, Rei
    assign("bin/plchar/pl567.emi", {4, 5, std::nullopt}); // Momo, Peco
    add_service_actors(disc, result);
    return result;
}

} // namespace

extern "C" bool engine_load_sprites(const char* source, std::vector<engine::sim::RenderImage>* sprites,
                                    engine::core::Str* error) {
    return bof3::legacy::load_catalog(source, sprites, error, party_sprites);
}
