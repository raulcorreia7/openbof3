#include "field_tile_bake.hpp"

#include "pixel_decode.hpp"

#include <algorithm>
#include <stdexcept>
#include <utility>

namespace bof3::assets::import {
std::vector<MapQuad> DecodeMapGeometry(const bof3::assets::formats::MapLayout& map, ByteSpan executable,
                                       std::vector<u32>& descriptors);
} // namespace bof3::assets::import

namespace bof3::assets::import::field_bake {

using namespace bof3::assets::formats;

constexpr u32 kBankShift = 28u;
constexpr u32 kBankMask = 3u;
constexpr u32 kDescriptorQuadFlag = 0x800u;
constexpr u32 kDescriptorQuadMask = 0x7ffu;
constexpr u32 kDescriptorRectMask = 0x700u;
constexpr u32 kDescriptorIndexMask = 255u;
constexpr u32 kDefaultTileSpan = kTileSize - 1u;
constexpr u32 kFlipRotateFlag = 4u;
constexpr u32 kTexPageWords = 128u;
constexpr u32 kWordBits = 16u;
constexpr u32 kPaletteRowColors = 256u;
constexpr u32 kPaletteStripColors = 16u;
constexpr u32 kPaletteStripsPerRow = kPaletteRowColors / kPaletteStripColors;
constexpr u32 kPaletteStripMask = kPaletteStripColors - 1u;
constexpr u32 kPaletteStripShift = 4u;
constexpr usize kRgbChannels = 3u;
constexpr usize kRgbaChannels = 4u;
constexpr usize kAlphaChannelIndex = 3u;
constexpr u32 kOpaqueAlphaMask = 0xff000000u;
constexpr u32 kGreenShiftBits = 8u;
constexpr u32 kBlueShiftBits = 16u;

TextureQuad TileUv(const MapBank& bank, u32 descriptor) {
    if ((descriptor & kDescriptorQuadFlag) != 0u) return bank.quads.at(descriptor & kDescriptorQuadMask);

    const u32 index = descriptor & kDescriptorIndexMask;
    MapRect rect{
        static_cast<u8>((index % kTileSize) * kTileSize),
        static_cast<u8>((index / kTileSize) * kTileSize),
        static_cast<u8>(kDefaultTileSpan),
        static_cast<u8>(kDefaultTileSpan),
    };
    if ((descriptor & kDescriptorRectMask) != 0u) rect = bank.rectangles.at(index);
    const auto right = static_cast<u8>(rect.u + rect.du);
    const auto bottom = static_cast<u8>(rect.v + rect.dv);
    return {{{rect.u, rect.v}, {right, rect.v}, {rect.u, bottom}, {right, bottom}}};
}

MapUv Texel(const TextureQuad& quad, u32 orientation, u32 x, u32 y) {
    constexpr u32 kEdge = kTileSize - 1u;
    if ((orientation & 1u) != 0u) x = kEdge - x;
    if ((orientation & 2u) != 0u) y = kEdge - y;
    if ((orientation & kFlipRotateFlag) != 0u) {
        std::swap(x, y);
        y = kEdge - y;
    }
    const auto sample = [x, y](u32 a, u32 b, u32 c, u32 d) {
        constexpr u32 kScale = kEdge * kEdge;
        const u32 top = a * (kEdge - x) + b * x;
        const u32 bottom = c * (kEdge - x) + d * x;
        return static_cast<u8>((top * (kEdge - y) + bottom * y + kScale / 2u) / kScale);
    };
    constexpr usize kBottomRightCorner = 3u;
    return {
        sample(quad[0].u, quad[1].u, quad[2].u, quad[kBottomRightCorner].u),
        sample(quad[0].v, quad[1].v, quad[2].v, quad[kBottomRightCorner].v),
    };
}

bool TextureCopy::Touches(const MapLayout& map, u32 descriptor) const {
    if (!descriptor) return false;
    const u32 bank = (descriptor >> kBankShift) & kBankMask;
    const u32 pixels = (descriptor >> 31u) != 0u ? 4u : 2u;
    const auto quad = TileUv(map.banks[bank], descriptor);
    const auto [left, right] = std::ranges::minmax(quad, {}, &MapUv::u);
    const auto [top, bottom] = std::ranges::minmax(quad, {}, &MapUv::v);
    return bank * kTexPageWords + left.u / pixels < x + width && bank * kTexPageWords + right.u / pixels >= x &&
           top.v < y + height && bottom.v >= y;
}

namespace {

struct PaletteStripLut {
    std::array<const u16*, kPaletteStripsPerRow> strips{};
    bool all_valid = true;
};

[[nodiscard]] PaletteStripLut BuildPaletteStripLut(Span<const u16> palette, u32 row, bool indexed4, u32 clut,
                                                   Span<const PaletteCopy> pal_copies) noexcept {
    std::array<usize, kPaletteStripsPerRow> offsets{};
    for (u32 s = 0u; s < kPaletteStripsPerRow; ++s) {
        offsets[s] = usize{row} * kPaletteRowColors + usize{s} * kPaletteStripColors;
    }
    u16 matched = 0u;
    for (const auto& pal_copy : pal_copies) {
        if (pal_copy.dst_row != row || pal_copy.dst_sub >= kPaletteStripsPerRow) continue;
        const auto bit = static_cast<u16>(1u << pal_copy.dst_sub);
        if ((matched & bit) != 0u) continue;
        offsets[pal_copy.dst_sub] =
            usize{pal_copy.src_row} * kPaletteRowColors + usize{pal_copy.src_sub} * kPaletteStripColors;
        matched |= bit;
    }

    PaletteStripLut lut{};
    const u32 begin_strip = indexed4 ? clut : 0u;
    const u32 end_strip = indexed4 ? (clut + 1u) : kPaletteStripsPerRow;
    for (u32 s = begin_strip; s < end_strip; ++s) {
        if (offsets[s] + kPaletteStripColors <= palette.size()) {
            lut.strips[s] = palette.data() + offsets[s];
        } else {
            lut.all_valid = false;
        }
    }
    return lut;
}

struct TileBounds {
    u32 x_min = 0u;
    u32 x_max = 0u;
    u32 y_min = 0u;
    u32 y_max = 0u;
};

[[nodiscard]] TileBounds ComputeTileBounds(const TextureQuad& quad, u32 bank, bool indexed4) noexcept {
    const u32 pixels = indexed4 ? 4u : 2u;
    const auto [u_min, u_max] = std::ranges::minmax(quad, {}, &MapUv::u);
    const auto [v_min, v_max] = std::ranges::minmax(quad, {}, &MapUv::v);
    return {bank * kTexPageWords + u_min.u / pixels, bank * kTexPageWords + u_max.u / pixels, v_min.v, v_max.v};
}

[[nodiscard]] bool TileOverlapsCopy(const TileBounds& bounds, const TextureCopy& copy) noexcept {
    if (copy.width == 0u || copy.height == 0u) return false;
    return u64{bounds.x_min} < u64{copy.x} + copy.width && bounds.x_max >= copy.x &&
           u64{bounds.y_min} < u64{copy.y} + copy.height && bounds.y_max >= copy.y;
}

[[nodiscard]] bool TileImageInBounds(const WordGrid& image, const TileBounds& bounds, const TextureCopy& copy,
                                     bool has_copy) noexcept {
    if (bounds.x_max >= image.width || bounds.y_max >= image.height) return false;
    const usize max_idx = usize{bounds.y_max} * image.width + bounds.x_max;
    if (max_idx >= image.words.size()) return false;
    if (!has_copy) return true;
    const u64 src_x_max = u64{copy.source_x} + copy.width - 1u;
    const u64 src_y_max = u64{copy.source_y} + copy.height - 1u;
    return src_x_max < image.width && src_y_max < image.height &&
           src_y_max * image.width + src_x_max < image.words.size();
}

void WriteBakedPixel(byte* row_ptr, u32 x, const DecodedPixel& px, std::array<u32, kRgbChannels>& sum,
                     u32& count) noexcept {
    if (px.a == 0u) return;
    byte* dst = row_ptr + usize{x} * kRgbaChannels;
    dst[0] = static_cast<byte>(px.r);
    dst[1] = static_cast<byte>(px.g);
    dst[2] = static_cast<byte>(px.b);
    dst[kAlphaChannelIndex] = static_cast<byte>(px.a);
    sum[0] += px.r;
    sum[1] += px.g;
    sum[2] += px.b;
    ++count;
}

constexpr usize kChannelLutSize = 32u;
constexpr u32 kAbrMask = 3u;
constexpr u32 kIndexed4PixelMask = 3u;
constexpr u32 kIndexed4BitsPerPixel = 4u;
constexpr u32 kIndexed4ValueMask = 15u;
constexpr u32 kOrientationMask = 7u;

[[nodiscard]] std::array<u8, kChannelLutSize> BuildChannelLightLut(u32 light) noexcept {
    constexpr u32 kChannelMax = 31u;
    constexpr u32 kMaxByte = 255u;
    constexpr u32 kNeutralLight = 128u;
    std::array<u8, kChannelLutSize> lut{};
    for (u32 raw = 0u; raw <= kChannelMax; ++raw) {
        lut[raw] = static_cast<u8>(std::min(kMaxByte, (raw * kMaxByte * light) / (kChannelMax * kNeutralLight)));
    }
    return lut;
}

[[nodiscard]] DecodedPixel DecodeTilePixelFast(u16 color, const std::array<u8, kChannelLutSize>& light_lut, bool semi,
                                               u32 abr) noexcept {
    constexpr u16 kStpBit = 0x8000u;
    constexpr u32 kChannelMask = 31u;
    constexpr u8 kMaxAlpha = 255u;
    constexpr u8 kHalfAlpha = 128u;
    if (color == 0u) return {};
    const u8 r = light_lut[color & kChannelMask];
    const u8 g = light_lut[(u32{color} >> 5u) & kChannelMask];
    const u8 b = light_lut[(u32{color} >> 10u) & kChannelMask];
    if (!semi || (color & kStpBit) == 0u) return {r, g, b, kMaxAlpha};
    if ((abr & kAbrMask) == 0u) return {r, g, b, kHalfAlpha};
    if (std::max({r, g, b}) == 0u) return {};
    return {r, g, b, kMaxAlpha};
}

[[nodiscard]] bool IsUnitRectQuad(const TextureQuad& quad) noexcept {
    constexpr u32 kEdge = kTileSize - 1u;
    constexpr usize kBottomRight = 3u;
    return quad[1].u == quad[0].u + kEdge && quad[1].v == quad[0].v && quad[2].u == quad[0].u &&
           quad[2].v == quad[0].v + kEdge && quad[kBottomRight].u == quad[1].u && quad[kBottomRight].v == quad[2].v;
}

[[nodiscard]] MapUv UnitRectTexel(MapUv origin, u32 orientation, u32 x, u32 y) noexcept {
    constexpr u32 kEdge = kTileSize - 1u;
    if ((orientation & 1u) != 0u) x = kEdge - x;
    if ((orientation & 2u) != 0u) y = kEdge - y;
    if ((orientation & kFlipRotateFlag) != 0u) {
        std::swap(x, y);
        y = kEdge - y;
    }
    return {static_cast<u8>(origin.u + x), static_cast<u8>(origin.v + y)};
}

template <bool Indexed4, bool HasCopy, bool UnitRect>
u32 BakeTileFast(const TextureQuad& quad, u32 orientation, u32 bank, u32 clut, u32 light, bool semi, u32 abr,
                 const WordGrid& image, const TextureCopy& copy, const PaletteStripLut& lut, bof3::FieldMap& area,
                 usize start) noexcept {
    const u16* const words = image.words.data();
    const u32 img_width = image.width;
    const u32 bank_x = bank * kTexPageWords;
    const u16* const fixed_strip = Indexed4 ? lut.strips[clut] : nullptr;
    const auto light_lut = BuildChannelLightLut(light);
    const usize row_stride = usize{area.atlas_width} * kRgbaChannels;
    byte* row_ptr = area.atlas.data() + start * kRgbaChannels;
    std::array<u32, kRgbChannels> sum{};
    u32 count = 0u;
    const auto decode_and_write = [&](u32 x, u32 u, u32 word) noexcept {
        u16 color = 0u;
        if constexpr (Indexed4) {
            color = fixed_strip[(word >> ((u & kIndexed4PixelMask) * kIndexed4BitsPerPixel)) & kIndexed4ValueMask];
        } else {
            const u32 index = (word >> ((u & 1u) * 8u)) & 255u;
            color = lut.strips[index >> kPaletteStripShift][index & kPaletteStripMask];
        }
        WriteBakedPixel(row_ptr, x, DecodeTilePixelFast(color, light_lut, semi, abr), sum, count);
    };

    if (!HasCopy && UnitRect && (orientation & kOrientationMask) == 0u) {
        const u32 u0 = quad[0].u;
        const u32 v0 = quad[0].v;
        for (u32 y = 0u; y < kTileSize; ++y) {
            const u16* const img_row = words + usize{v0 + y} * img_width + bank_x;
            for (u32 x = 0u; x < kTileSize; ++x) {
                const u32 u = u0 + x;
                decode_and_write(x, u, img_row[Indexed4 ? (u >> 2u) : (u >> 1u)]);
            }
            row_ptr += row_stride;
        }
    } else {
        for (u32 y = 0u; y < kTileSize; ++y) {
            for (u32 x = 0u; x < kTileSize; ++x) {
                const MapUv uv = UnitRect ? UnitRectTexel(quad[0], orientation, x, y) : Texel(quad, orientation, x, y);
                u32 wx = bank_x + (Indexed4 ? (uv.u >> 2u) : (uv.u >> 1u));
                u32 wy = uv.v;
                if constexpr (HasCopy) {
                    if (wx >= copy.x && wx < copy.x + copy.width && wy >= copy.y && wy < copy.y + copy.height) {
                        wx = copy.source_x + (wx - copy.x);
                        wy = copy.source_y + (wy - copy.y);
                    }
                }
                decode_and_write(x, uv.u, words[usize{wy} * img_width + wx]);
            }
            row_ptr += row_stride;
        }
    }
    if (count == 0u) return 0u;
    return kOpaqueAlphaMask | (sum[0] / count) | ((sum[1] / count) << kGreenShiftBits) |
           ((sum[2] / count) << kBlueShiftBits);
}

u32 DispatchBakeTileFast(const TextureQuad& quad, u32 orientation, u32 bank, u32 clut, u32 light, bool semi, u32 abr,
                         bool indexed4, bool has_copy, const WordGrid& image, const TextureCopy& copy,
                         const PaletteStripLut& lut, bof3::FieldMap& area, usize start) noexcept {
    const bool unit = IsUnitRectQuad(quad);
    if (indexed4) {
        if (has_copy) {
            return unit ? BakeTileFast<true, true, true>(quad, orientation, bank, clut, light, semi, abr, image, copy,
                                                         lut, area, start)
                        : BakeTileFast<true, true, false>(quad, orientation, bank, clut, light, semi, abr, image, copy,
                                                          lut, area, start);
        }
        return unit ? BakeTileFast<true, false, true>(quad, orientation, bank, clut, light, semi, abr, image, copy, lut,
                                                      area, start)
                    : BakeTileFast<true, false, false>(quad, orientation, bank, clut, light, semi, abr, image, copy,
                                                       lut, area, start);
    }
    if (has_copy) {
        return unit ? BakeTileFast<false, true, true>(quad, orientation, bank, clut, light, semi, abr, image, copy, lut,
                                                      area, start)
                    : BakeTileFast<false, true, false>(quad, orientation, bank, clut, light, semi, abr, image, copy,
                                                       lut, area, start);
    }
    return unit ? BakeTileFast<false, false, true>(quad, orientation, bank, clut, light, semi, abr, image, copy, lut,
                                                   area, start)
                : BakeTileFast<false, false, false>(quad, orientation, bank, clut, light, semi, abr, image, copy, lut,
                                                    area, start);
}

} // namespace

u32 FieldTexture::SampleIndex(u32 bank, MapUv uv, bool indexed4, const TextureCopy& copy) const {
    const u32 pixels = indexed4 ? 4u : 2u;
    const u32 colors = indexed4 ? 16u : 256u;
    u32 x = bank * kTexPageWords + uv.u / pixels;
    u32 y = uv.v;
    // The disc never copies from a region written by another command.
    if (copy.width != 0u && copy.height != 0u && x >= copy.x && x < copy.x + copy.width && y >= copy.y &&
        y < copy.y + copy.height) {
        x = copy.source_x + (x - copy.x);
        y = copy.source_y + (y - copy.y);
    }
    const u32 offset = y * image.width + x;
    const u32 word = image.words.at(offset);
    return (word >> ((uv.u % pixels) * (kWordBits / pixels))) & (colors - 1u);
}

u16 FieldTexture::Sample(u32 bank, u32 clut, MapUv uv, bool indexed4, const TextureCopy& copy,
                         Span<const PaletteCopy> pal_copies) const {
    // SLUS +0xbf580 and +0xbf78c select 4-bit textures with bit 31.
    // Their sixteen-color palettes share the first 256-color row.
    const u32 index = SampleIndex(bank, uv, indexed4, copy);
    const u32 row = indexed4 ? 0u : clut;
    const u32 col = indexed4 ? (clut * kPaletteStripColors + index) : index;
    if (!pal_copies.empty()) {
        const u32 sub = col >> kPaletteStripShift;
        for (const auto& pal_copy : pal_copies) {
            if (row == pal_copy.dst_row && sub == pal_copy.dst_sub) {
                return palette.at(pal_copy.src_row * kPaletteRowColors + pal_copy.src_sub * kPaletteStripColors +
                                  (col & kPaletteStripMask));
            }
        }
    }
    return palette.at(row * kPaletteRowColors + col);
}

bool FieldTexture::UsesPaletteStrip(const MapLayout& map, u32 desc, const TextureCopy& copy, u32 dst_row,
                                    u32 dst_sub) const {
    if (!desc) return false;
    const bool indexed4 = (desc & 0x80000000u) != 0u;
    const u32 clut = (desc >> 24u) & 15u;
    if (indexed4) return dst_row == 0u && dst_sub == clut;
    if (dst_row != clut) return false;
    const u32 bank = (desc >> kBankShift) & kBankMask;
    const auto quad = TileUv(map.banks[bank], desc);
    for (u32 y = 0u; y < kTileSize; ++y) {
        for (u32 x = 0u; x < kTileSize; ++x) {
            if (SampleIndex(bank, Texel(quad, desc >> kBlueShiftBits, x, y), false, copy) / kPaletteStripColors ==
                dst_sub)
                return true;
        }
    }
    return false;
}

TextureCopy MakeTextureCopy(const WordGrid& image, u32 target, u32 source) {
    const TextureCopy copy{
        ((target >> 20u) & 15u) * 128u + ((target >> 8u) & 255u) / 2u,
        target & 255u,
        source >> 24u,
        ((source >> 16u) & 255u) + 1u,
        ((target >> 16u) & 15u) * 128u + ((source >> 8u) & 255u) / 2u,
        source & 255u,
    };
    if (std::max(copy.x, copy.source_x) + copy.width > image.width ||
        std::max(copy.y, copy.source_y) + copy.height > image.height) {
        throw std::runtime_error("field animation outside texture upload");
    }
    return copy;
}

bool DescriptorValid(const MapLayout& map, u32 desc) noexcept {
    if (desc == 0u) return true;
    const u32 bank_idx = (desc >> kBankShift) & kBankMask;
    const auto& bank = map.banks[bank_idx];
    if ((desc & kDescriptorQuadFlag) != 0u) return (desc & kDescriptorQuadMask) < bank.quads.size();
    if ((desc & kDescriptorRectMask) != 0u) return (desc & kDescriptorIndexMask) < bank.rectangles.size();
    return true;
}

// Bake once at load time. The host needs only RGBA8 and the grid of atlas slots.
u32 BakeTile(const MapLayout& map, const FieldTexture& texture, bof3::FieldMap& area, usize slot,
             const AtlasSlot& source) {
    const u32 desc = source.descriptor;
    if (desc == 0u) return 0u;
    const u32 bank = (desc >> kBankShift) & kBankMask;
    const u32 clut = (desc >> 24u) & 15u;
    const bool indexed4 = (desc & 0x80000000u) != 0u;
    const u32 light = (desc >> 16u) & 0xf8u;
    const bool semi = ((desc >> 15u) & 1u) != 0u;
    const u32 abr = (desc >> 12u) & 3u;
    const auto quad = TileUv(map.banks[bank], desc);
    const u32 orientation = desc >> kBlueShiftBits;
    const usize start = ((slot / kAtlasColumns) * area.atlas_width + slot % kAtlasColumns) * kTileSize;
    const u32 row = indexed4 ? 0u : clut;
    const PaletteStripLut lut = BuildPaletteStripLut(texture.palette, row, indexed4, clut, source.pal_copies);
    const TileBounds bounds = ComputeTileBounds(quad, bank, indexed4);
    const bool has_copy = TileOverlapsCopy(bounds, source.copy);
    if (lut.all_valid && TileImageInBounds(texture.image, bounds, source.copy, has_copy)) {
        return DispatchBakeTileFast(quad, orientation, bank, clut, light, semi, abr, indexed4, has_copy, texture.image,
                                    source.copy, lut, area, start);
    }

    const usize row_stride = usize{area.atlas_width} * kRgbaChannels;
    byte* row_ptr = area.atlas.data() + start * kRgbaChannels;
    std::array<u32, kRgbChannels> sum{};
    u32 count = 0u;
    for (u32 y = 0u; y < kTileSize; ++y) {
        for (u32 x = 0u; x < kTileSize; ++x) {
            const u16 color =
                texture.Sample(bank, clut, Texel(quad, orientation, x, y), indexed4, source.copy, source.pal_copies);
            WriteBakedPixel(row_ptr, x, DecodeTilePixel(color, light, semi, abr), sum, count);
        }
        row_ptr += row_stride;
    }
    if (count == 0u) return 0u;
    return kOpaqueAlphaMask | (sum[0] / count) | ((sum[1] / count) << kGreenShiftBits) |
           ((sum[2] / count) << kBlueShiftBits);
}

constexpr f32 kCornerHeightScale = 16.0f;
constexpr usize kCornerBackRight = 3u;

FieldTexture DecodeTerrain(const EmiArchive& archive, ByteSpan executable, FieldMap& area,
                           std::vector<TileSource>* sources) {
    const auto map = ParseArea(Entry(archive, kUsaAddresses.map));
    const auto& layout = map.Layout();
    FieldTexture texture{
        ParseTexture(kFieldUpload, Entry(archive, kFieldUpload, kFieldTextureType)).image,
        ParsePalette(kFieldPalette, Entry(archive, kFieldPalette)).colors,
    };
    area.width = layout.width;
    area.height = layout.height;
    area.decoded_cell_count = static_cast<u32>(layout.cells.size());
    const u32 bg = layout.colors[0];
    const f32 bg_r = static_cast<f32>(bg & 31u) / 31.0f;
    const f32 bg_g = static_cast<f32>((bg >> 5u) & 31u) / 31.0f;
    const f32 bg_b = static_cast<f32>((bg >> 10u) & 31u) / 31.0f;
    area.clear_color = Vec4{bg_r, bg_g, bg_b, 1.0f};
    auto descriptors = layout.descriptors;
    area.geometry = DecodeMapGeometry(layout, executable, descriptors);
    DecodeCellPatches(layout, descriptors, area);
    const auto slots = BuildAnimatedSlots(layout, texture, descriptors, area);
    area.atlas_width = kAtlasColumns * kTileSize;
    area.atlas_height = static_cast<u32>((slots.size() + kAtlasColumns - 1u) / kAtlasColumns) * kTileSize;
    area.atlas.resize(usize{area.atlas_width} * area.atlas_height * kRgbaChannels);
    area.tile_blend.resize(slots.size(), 0u);
    if (sources) sources->assign(slots.size(), TileSource{});
    std::vector<u32> colors(slots.size());
    for (usize i = 0u; i < colors.size(); ++i) {
        const u32 desc = slots[i].descriptor;
        if (sources && desc && DescriptorValid(layout, desc)) {
            const auto& bank = layout.banks[(desc >> kBankShift) & kBankMask];
            (*sources)[i] = {desc, TileUv(bank, desc)};
        }
        const u32 semi = (desc >> 15u) & 1u;
        const u32 abr = (desc >> 12u) & kAbrMask;
        area.tile_blend[i] = static_cast<u8>(semi | (abr << 1u));
        colors[i] = BakeTile(layout, texture, area, i, slots[i]);
    }

    area.tiles.reserve(layout.tiles.size());
    area.cell_codes.reserve(layout.tiles.size());
    area.corner_heights.reserve(layout.tiles.size());
    area.cell_flags.reserve(layout.tiles.size());
    area.grid.reserve(layout.tiles.size());
    area.colors.reserve(layout.tiles.size());
    for (const auto& tile : layout.tiles) {
        const auto flags = bof3::DecodeCellCodeFlags(tile.code);
        area.tiles.push_back(bof3::HasFlag(flags, bof3::CellFlags::Blocked) ? 1u : 0u);
        area.cell_codes.push_back(tile.code);
        area.cell_flags.push_back(flags);
        area.grid.push_back(tile.grid);
        area.corner_heights.push_back({
            static_cast<f32>(tile.corners[0]) / kCornerHeightScale,
            static_cast<f32>(tile.corners[1]) / kCornerHeightScale,
            static_cast<f32>(tile.corners[2]) / kCornerHeightScale,
            static_cast<f32>(tile.corners[kCornerBackRight]) / kCornerHeightScale,
        });
        area.colors.push_back(colors.at(tile.grid));
    }
    if (!layout.heights.empty()) {
        area.lifted_corner_heights.reserve(layout.tiles.size());
        for (usize i = 0u; i < layout.tiles.size(); ++i) {
            const i32 lift = i < layout.heights.size() ? static_cast<i8>(std::to_integer<u8>(layout.heights[i])) : 0;
            const auto& tc = layout.tiles[i].corners;
            area.lifted_corner_heights.push_back({
                static_cast<f32>(static_cast<i8>(tc[0] + lift)) / kCornerHeightScale,
                static_cast<f32>(static_cast<i8>(tc[1] + lift)) / kCornerHeightScale,
                static_cast<f32>(static_cast<i8>(tc[2] + lift)) / kCornerHeightScale,
                static_cast<f32>(static_cast<i8>(tc[kCornerBackRight] + lift)) / kCornerHeightScale,
            });
        }
    }
    return texture;
}

} // namespace bof3::assets::import::field_bake
