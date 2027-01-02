#pragma once

#include <bof3/assets/formats/area.hpp>
#include <bof3/assets/formats/emi.hpp>
#include <bof3/assets/formats/texture.hpp>
#include <bof3/assets/schema/content.hpp>

#include <array>
#include <vector>

namespace bof3::assets::import::field_bake {

inline constexpr u16 kFieldTextureType = 3u;
inline constexpr u32 kFieldUpload = 0x0a081000u;
inline constexpr u32 kFieldPalette = 0x80033e00u;
inline constexpr u32 kTileSize = 16u;
inline constexpr u32 kAtlasColumns = 32u;
inline constexpr usize kQuadCornerCount = 4u;

namespace internal {
inline constexpr u16 kGateAlwaysPrimary = 0x4001u;
inline constexpr u16 kGateAlwaysAlt = 0xfc01u;
inline constexpr u16 kGateDisabledMin = 0x4000u;
inline constexpr u16 kGateNegatedBit = 0x2000u;
inline constexpr u32 kGateBankShift = 8u;
inline constexpr u32 kGateBankMask = 31u;
inline constexpr u32 kGateLowBankShift = 6u;
inline constexpr u32 kGateFlagMask = 63u;
inline constexpr u32 kOpcodeVramCopy = 0x82u;
inline constexpr u32 kOpcodePaletteCycle = 0x80u;
inline constexpr usize kMinVramCopyWords = 3u;
inline constexpr u32 kCutoffShiftBits = 24u;
inline constexpr u32 kVramPaletteRowBase = 3u;
inline constexpr u32 kPaletteStripColors = 16u;
inline constexpr u32 kPaletteRowColors = 256u;
inline constexpr u64 kMaxCombinedPeriod = 1024u;
inline constexpr u64 kRowHashShiftBits = 4u;
} // namespace internal

using TextureQuad = std::array<bof3::assets::formats::MapUv, kQuadCornerCount>;

struct TileSource {
    u32 descriptor{};
    TextureQuad uv{};
};

// Direct scene bindings use the original panel coordinates before texture cropping.
// Like tile sources, these records live only for the duration of a field bake.
struct PanelFace {
    u16 clut;
    u8 left, top, right, bottom;
};

struct PanelSource {
    u8 range, flags;
    std::vector<PanelFace> faces;
};

struct FieldSources {
    std::vector<TileSource> tiles;
    std::vector<PanelSource> panels;
};

// Texture pages span 128 words. SLUS +0xc2830 uses horizontal positions
// measured in eight-bit texels and vertical positions measured in rows.
struct TextureCopy {
    u32 x = 0u;
    u32 y = 0u;
    u32 width = 0u;
    u32 height = 0u;
    u32 source_x = 0u;
    u32 source_y = 0u;

    [[nodiscard]] bool Touches(const bof3::assets::formats::MapLayout& map, u32 descriptor) const;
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
    bof3::assets::formats::WordGrid image;
    std::vector<u16> palette;

    [[nodiscard]] u32 SampleIndex(u32 bank, bof3::assets::formats::MapUv uv, bool indexed4,
                                  const TextureCopy& copy) const;
    [[nodiscard]] u16 Sample(u32 bank, u32 clut, bof3::assets::formats::MapUv uv, bool indexed4,
                             const TextureCopy& copy, Span<const PaletteCopy> pal_copies) const;
    [[nodiscard]] bool UsesPaletteStrip(const bof3::assets::formats::MapLayout& map, u32 desc, const TextureCopy& copy,
                                        u32 dst_row, u32 dst_sub) const;
};

// Decode into a fresh field map. The original upload also supplies the importer's area models.
[[nodiscard]] FieldTexture DecodeTerrain(const formats::EmiArchive& archive, ByteSpan executable, FieldMap& area,
                                         std::vector<TileSource>* sources = nullptr);
void DecodeFieldModels(const formats::EmiArchive& archive, ByteSpan executable, usize index,
                       const FieldTexture& texture, FieldMap& area, std::vector<PanelSource>& panels);
void ApplyAnimGate(TileAnimation& animation, u16 gate) noexcept;

[[nodiscard]] TextureQuad TileUv(const bof3::assets::formats::MapBank& bank, u32 descriptor);
[[nodiscard]] bof3::assets::formats::MapUv Texel(const TextureQuad& quad, u32 orientation, u32 x, u32 y);
[[nodiscard]] TextureCopy MakeTextureCopy(const bof3::assets::formats::WordGrid& image, u32 target, u32 source);
[[nodiscard]] bool DescriptorValid(const bof3::assets::formats::MapLayout& map, u32 desc) noexcept;
[[nodiscard]] u32 BakeTile(const bof3::assets::formats::MapLayout& map, const FieldTexture& texture,
                           bof3::FieldMap& area, usize slot, const AtlasSlot& source);
[[nodiscard]] std::vector<AtlasSlot> BuildAnimatedSlots(const bof3::assets::formats::MapLayout& map,
                                                        const FieldTexture& texture,
                                                        const std::vector<u32>& descriptors, bof3::FieldMap& area);
void DecodeCellPatches(const bof3::assets::formats::MapLayout& layout, std::vector<u32>& descriptors,
                       bof3::FieldMap& area);

} // namespace bof3::assets::import::field_bake
