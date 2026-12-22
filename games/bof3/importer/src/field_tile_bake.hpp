#pragma once

#include <bof3/content.hpp>
#include <bof3/content/retail/area.hpp>
#include <bof3/content/retail/texture.hpp>

#include <array>
#include <vector>

namespace bof3::importer::field_bake {

inline constexpr u32 kFieldUpload = 0x0a081000u;
inline constexpr u32 kFieldPalette = 0x80033e00u;
inline constexpr u32 kTileSize = 16u;
inline constexpr u32 kAtlasColumns = 32u;

using TextureQuad = std::array<bof3::retail::MapUv, 4>;

// Texture pages span 128 words. SLUS +0xc2830 uses horizontal positions
// measured in eight-bit texels and vertical positions measured in rows.
struct TextureCopy {
    u32 x = 0u;
    u32 y = 0u;
    u32 width = 0u;
    u32 height = 0u;
    u32 source_x = 0u;
    u32 source_y = 0u;

    [[nodiscard]] bool touches(const bof3::retail::MapLayout& map, u32 descriptor) const;
};

struct PaletteCopy {
    u32 dst_row = 0u;
    u32 dst_sub = 0u;
    u32 src_row = 0u;
    u32 src_sub = 0u;
};

struct AtlasSlot {
    u32 descriptor = 0u;
    TextureCopy copy{};
    std::vector<PaletteCopy> pal_copies{};
};

struct FieldTexture {
    bof3::retail::WordGrid image;
    std::vector<u16> palette;

    [[nodiscard]] u32 sample_index(u32 bank, bof3::retail::MapUv uv, bool indexed4, const TextureCopy& copy) const;
    [[nodiscard]] u16 sample(u32 bank, u32 clut, bof3::retail::MapUv uv, bool indexed4, const TextureCopy& copy,
                             Span<const PaletteCopy> pal_copies) const;
    [[nodiscard]] bool uses_palette_strip(const bof3::retail::MapLayout& map, u32 desc, const TextureCopy& copy,
                                          u32 dst_row, u32 dst_sub) const;
};

[[nodiscard]] TextureQuad tile_uv(const bof3::retail::MapBank& bank, u32 descriptor);
[[nodiscard]] bof3::retail::MapUv texel(const TextureQuad& quad, u32 orientation, u32 x, u32 y);
[[nodiscard]] TextureCopy texture_copy(const bof3::retail::WordGrid& image, u32 target, u32 source);
[[nodiscard]] bool descriptor_valid(const bof3::retail::MapLayout& map, u32 desc) noexcept;
[[nodiscard]] u32 bake_tile(const bof3::retail::MapLayout& map, const FieldTexture& texture, bof3::FieldMap& area,
                            usize slot, const AtlasSlot& source);
[[nodiscard]] std::vector<AtlasSlot> build_animated_slots(const bof3::retail::MapLayout& map,
                                                          const FieldTexture& texture,
                                                          const std::vector<u32>& descriptors, bof3::FieldMap& area);
void decode_cell_patches(const bof3::retail::MapLayout& layout, std::vector<u32>& descriptors, bof3::FieldMap& area);

} // namespace bof3::importer::field_bake
