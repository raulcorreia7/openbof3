#include "field_tile_bake.hpp"

#include <bof3/compat/render.hpp>

#include <algorithm>
#include <stdexcept>
#include <utility>

namespace bof3::legacy::field_bake {

using namespace bof3::retail;

TextureQuad tile_uv(const MapBank& bank, u32 descriptor) {
    if ((descriptor & 0x800u) != 0u) return bank.quads.at(descriptor & 0x7ffu);

    const u32 index = descriptor & 255u;
    MapRect rect{static_cast<u8>((index % 16u) * kTileSize), static_cast<u8>((index / 16u) * kTileSize), 15, 15};
    if ((descriptor & 0x700u) != 0u) rect = bank.rectangles.at(index);
    const auto right = static_cast<u8>(rect.u + rect.du);
    const auto bottom = static_cast<u8>(rect.v + rect.dv);
    return {{{rect.u, rect.v}, {right, rect.v}, {rect.u, bottom}, {right, bottom}}};
}

MapUv texel(const TextureQuad& quad, u32 orientation, u32 x, u32 y) {
    constexpr u32 edge = kTileSize - 1u;
    if ((orientation & 1u) != 0u) x = edge - x;
    if ((orientation & 2u) != 0u) y = edge - y;
    if ((orientation & 4u) != 0u) {
        std::swap(x, y);
        y = edge - y;
    }
    const auto sample = [x, y](u32 a, u32 b, u32 c, u32 d) {
        constexpr u32 scale = edge * edge;
        const u32 top = a * (edge - x) + b * x;
        const u32 bottom = c * (edge - x) + d * x;
        return static_cast<u8>((top * (edge - y) + bottom * y + scale / 2u) / scale);
    };
    return {sample(quad[0].u, quad[1].u, quad[2].u, quad[3].u), sample(quad[0].v, quad[1].v, quad[2].v, quad[3].v)};
}

bool TextureCopy::touches(const MapLayout& map, u32 descriptor) const {
    if (!descriptor) return false;
    const u32 bank = (descriptor >> 28u) & 3u;
    const u32 pixels = (descriptor >> 31u) != 0u ? 4u : 2u;
    const auto quad = tile_uv(map.banks[bank], descriptor);
    const auto [left, right] = std::ranges::minmax(quad, {}, &MapUv::u);
    const auto [top, bottom] = std::ranges::minmax(quad, {}, &MapUv::v);
    return bank * 128u + left.u / pixels < x + width && bank * 128u + right.u / pixels >= x && top.v < y + height &&
           bottom.v >= y;
}

u32 FieldTexture::sample_index(u32 bank, MapUv uv, bool indexed4, const TextureCopy& copy) const {
    const u32 pixels = indexed4 ? 4u : 2u;
    const u32 colors = indexed4 ? 16u : 256u;
    u32 x = bank * 128u + uv.u / pixels;
    u32 y = uv.v;
    // The disc never copies from a region written by another command.
    if (x >= copy.x && x < copy.x + copy.width && y >= copy.y && y < copy.y + copy.height) {
        x = copy.source_x + (x - copy.x);
        y = copy.source_y + (y - copy.y);
    }
    const u32 offset = y * image.width + x;
    const u32 word = image.words.at(offset);
    return (word >> ((uv.u % pixels) * (16u / pixels))) & (colors - 1u);
}

u16 FieldTexture::sample(u32 bank, u32 clut, MapUv uv, bool indexed4, const TextureCopy& copy,
                         Span<const PaletteCopy> pal_copies) const {
    // SLUS +0xbf580 and +0xbf78c select 4-bit textures with bit 31.
    // Their sixteen-color palettes share the first 256-color row.
    const u32 index = sample_index(bank, uv, indexed4, copy);
    const u32 row = indexed4 ? 0u : clut;
    const u32 col = indexed4 ? (clut * 16u + index) : index;
    const u32 sub = col / 16u;
    for (const auto& pal_copy : pal_copies) {
        if (row == pal_copy.dst_row && sub == pal_copy.dst_sub) {
            return palette.at(pal_copy.src_row * 256u + pal_copy.src_sub * 16u + (col % 16u));
        }
    }
    return palette.at(row * 256u + col);
}

bool FieldTexture::uses_palette_strip(const MapLayout& map, u32 desc, const TextureCopy& copy, u32 dst_row,
                                      u32 dst_sub) const {
    if (!desc) return false;
    const bool indexed4 = (desc & 0x80000000u) != 0u;
    const u32 clut = (desc >> 24u) & 15u;
    if (indexed4) return dst_row == 0u && dst_sub == clut;
    if (dst_row != clut) return false;
    const u32 bank = (desc >> 28u) & 3u;
    const auto quad = tile_uv(map.banks[bank], desc);
    for (u32 y = 0u; y < kTileSize; ++y) {
        for (u32 x = 0u; x < kTileSize; ++x) {
            if (sample_index(bank, texel(quad, desc >> 16u, x, y), false, copy) / 16u == dst_sub) return true;
        }
    }
    return false;
}

TextureCopy texture_copy(const WordGrid& image, u32 target, u32 source) {
    const TextureCopy copy{((target >> 20u) & 15u) * 128u + ((target >> 8u) & 255u) / 2u,
                           target & 255u,
                           source >> 24u,
                           ((source >> 16u) & 255u) + 1u,
                           ((target >> 16u) & 15u) * 128u + ((source >> 8u) & 255u) / 2u,
                           source & 255u};
    if (std::max(copy.x, copy.source_x) + copy.width > image.width ||
        std::max(copy.y, copy.source_y) + copy.height > image.height) {
        throw std::runtime_error("field animation outside texture upload");
    }
    return copy;
}

bool descriptor_valid(const MapLayout& map, u32 desc) noexcept {
    if (desc == 0u) return true;
    const u32 bank_idx = (desc >> 28u) & 3u;
    const auto& bank = map.banks[bank_idx];
    if ((desc & 0x800u) != 0u) return (desc & 0x7ffu) < bank.quads.size();
    if ((desc & 0x700u) != 0u) return (desc & 255u) < bank.rectangles.size();
    return true;
}

// Bake once at load time. The host needs only RGBA8 and the grid of atlas slots.
u32 bake_tile(const MapLayout& map, const FieldTexture& texture, bof3::FieldMap& area, usize slot,
              const AtlasSlot& source) {
    const u32 desc = source.descriptor;
    if (desc == 0u) return 0u;
    const u32 bank = (desc >> 28u) & 3u;
    const u32 clut = (desc >> 24u) & 15u;
    const bool indexed4 = (desc & 0x80000000u) != 0u;
    const u32 light = (desc >> 16u) & 0xf8u;
    const bool semi = ((desc >> 15u) & 1u) != 0u;
    const u32 abr = (desc >> 12u) & 3u;
    const auto quad = tile_uv(map.banks[bank], desc);
    const usize start = ((slot / kAtlasColumns) * area.atlas_width + slot % kAtlasColumns) * kTileSize;
    std::array<u32, 3> sum{};
    u32 count = 0u;
    for (u32 y = 0u; y < kTileSize; ++y) {
        for (u32 x = 0u; x < kTileSize; ++x) {
            const u16 color =
                texture.sample(bank, clut, texel(quad, desc >> 16u, x, y), indexed4, source.copy, source.pal_copies);
            const auto px = bof3::compat::decode_ps1_tile_pixel(color, light, semi, abr);
            if (px.a == 0u) continue;
            const usize pixel = (start + y * area.atlas_width + x) * 4u;
            area.atlas[pixel + 0u] = static_cast<byte>(px.r);
            area.atlas[pixel + 1u] = static_cast<byte>(px.g);
            area.atlas[pixel + 2u] = static_cast<byte>(px.b);
            area.atlas[pixel + 3u] = static_cast<byte>(px.a);
            sum[0] += px.r;
            sum[1] += px.g;
            sum[2] += px.b;
            ++count;
        }
    }
    if (count == 0u) return 0u;
    return 0xff000000u | (sum[0] / count) | ((sum[1] / count) << 8u) | ((sum[2] / count) << 16u);
}

} // namespace bof3::legacy::field_bake
