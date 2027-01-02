#pragma once

#include <bof3/assets/formats/texture.hpp>
#include <bof3/assets/schema/ui_art.hpp>

#include "area_sprites.hpp"
#include "catalog.hpp"
#include "pixel_decode.hpp"

#include <array>
#include <stdexcept>
#include <vector>

namespace bof3::assets::import::ui_assets {

using bof3::assets::formats::EmiArchive;
using bof3::assets::formats::WordGrid;
using sim::RenderImage;

inline constexpr u32 kUiTextureFileType = 3u;
inline constexpr u32 kWordBits = 16u;
inline constexpr usize kRgbaBytesPerPixel = 4u;
inline constexpr u32 kBpp4 = 4u;
inline constexpr u32 kBpp8 = 8u;

// START and FIRST uploads shared by the retail art catalog and the UI chrome atlases.
inline constexpr u32 kLabelUpload = 0x1c000200u;
inline constexpr u32 kLabelPalette = 0x80033e00u;
inline constexpr u32 kFontUpload = 0x1e000200u;
inline constexpr u32 kFaceUpload = 0x1c080200u;
inline constexpr u32 kCommandUpload = 0x080f0201u;
inline constexpr u32 kTextPalette = 0x80033800u;
inline constexpr u32 kFramePalette = 0x80033a00u;
inline constexpr u32 kFacePalette = 0x80033c00u;
inline constexpr u32 kCmdCount = 14u;
inline constexpr u32 kCmdCols = 7u;
inline constexpr u32 kCmdClutBase = 8u;
inline constexpr u32 kCmdSize = 24u;

struct RegionSpec {
    u32 clut, x, y, w, h;
};
inline constexpr RegionSpec kCursor{2u, 204u, 156u, 24u, 12u};

inline WordGrid Texture(const EmiArchive& archive, u32 upload) {
    return bof3::assets::formats::ParseTexture(upload, Entry(archive, upload, kUiTextureFileType)).image;
}

inline std::vector<u16> Palette(const EmiArchive& archive, u32 address) {
    return bof3::assets::formats::ParsePalette(address, Entry(archive, address)).colors;
}

struct Sheet {
    const WordGrid& grid;
    Span<u16> colors;
    u32 bits;

    u16 Sample(u32 x, u32 y, u32 clut) const {
        const u32 pixels = kWordBits / bits;
        if (x / pixels >= grid.width || y >= grid.height) throw std::runtime_error("invalid UI texture coordinates");
        const auto word = u32{grid.words[usize{y} * grid.width + x / pixels]};
        const auto count = 1u << bits;
        const auto index = clut * count + ((word >> (x % pixels * bits)) & (count - 1u));
        if (index >= colors.size()) throw std::runtime_error("missing UI palette");
        return colors[index];
    }
};

template <const auto& Channels = kRgb5To8Exact> inline RenderImage Decode(u32 width, u32 height, const auto& sample) {
    RenderImage image{};
    image.width = width;
    image.height = height;
    image.rgba.resize(usize{width} * height * kRgbaBytesPerPixel);
    for (u32 y = 0; y < height; ++y) {
        for (u32 x = 0; x < width; ++x) {
            const u32 color = sample(x, y);
            if (color == 0u) continue;
            WriteRgb555Rgba<Channels>(image.rgba, (usize{y} * width + x) * kRgbaBytesPerPixel, color);
        }
    }
    return image;
}

template <const auto& Channels = kRgb5To8Exact>
inline RenderImage Region(Sheet sheet, u32 clut, u32 left, u32 top, u32 width, u32 height) {
    return Decode<Channels>(width, height, [&](u32 x, u32 y) { return sheet.Sample(left + x, top + y, clut); });
}

// The second band uses palette 7, which omits the shadow on selected rows.
inline RenderImage DecodeLatin(Sheet font) {
    constexpr u32 kMenuFontRows = 3u;
    constexpr u32 kWidth = 248u, kGlyphHeight = 12u, kFirstRow = 72u, kSelectedClut = 7u;
    constexpr u32 kBandHeight = kMenuFontRows * kGlyphHeight;
    return Decode(kWidth, 2u * kBandHeight, [&](u32 x, u32 y) {
        return font.Sample(x, kFirstRow + y % kBandHeight, y < kBandHeight ? 0u : kSelectedClut);
    });
}

inline constexpr u32 kFaceCols = 6u;
inline constexpr u32 kFaceWidth = 40u;
inline constexpr u32 kFaceHeight = 48u;

enum class PortraitPaletteBank : u8 {
    FrameRow1 = 1u, // VRAM y = 481 (first.emi 0x80033a00)
    FaceRow2 = 2u,  // VRAM y = 482 (first.emi 0x80033c00)
};

struct PortraitAtlasEntry {
    u32 slot;
    u32 clut_index;
    PortraitPaletteBank bank;

    [[nodiscard]] constexpr bool operator==(const PortraitAtlasEntry&) const noexcept = default;
};

// Authoritative retail g_MenuPortraitAtlas (bof3-decomp include/game/character.h:129-139,
// src/overlays/menu/sisyou/00/master.c:660-672, master_windows.c:214-218, 242-246).
// Slot = (v / 48) * 6 + (u / 40); clut_y + 0x1E0 selects row 1 (481) or row 2 (482).
inline constexpr std::array<PortraitAtlasEntry, 12> kRetailPortraitAtlas{{
    {3u, 11u, PortraitPaletteBank::FaceRow2},   // 0: CHAR_ID_RYU_YOUNG   (u=120, v=0,  clut_x=176, y=482)
    {7u, 15u, PortraitPaletteBank::FaceRow2},   // 1: CHAR_ID_NINA_YOUNG  (u=40,  v=48, clut_x=240, y=482)
    {2u, 2u, PortraitPaletteBank::FaceRow2},    // 2: CHAR_ID_GARR        (u=80,  v=0,  clut_x=32,  y=482)
    {4u, 12u, PortraitPaletteBank::FaceRow2},   // 3: CHAR_ID_TEEPO       (u=160, v=0,  clut_x=192, y=482)
    {5u, 13u, PortraitPaletteBank::FaceRow2},   // 4: CHAR_ID_REI         (u=200, v=0,  clut_x=208, y=482)
    {1u, 0u, PortraitPaletteBank::FaceRow2},    // 5: CHAR_ID_MOMO        (u=40,  v=0,  clut_x=0,   y=482)
    {8u, 13u, PortraitPaletteBank::FrameRow1},  // 6: CHAR_ID_PECO        (u=80,  v=48, clut_x=208, y=481)
    {0u, 1u, PortraitPaletteBank::FaceRow2},    // 7: CHAR_ID_RYU_ADULT   (u=0,   v=0,  clut_x=16,  y=482)
    {9u, 14u, PortraitPaletteBank::FrameRow1},  // 8: CHAR_ID_NINA_ADULT  (u=120, v=48, clut_x=224, y=481)
    {3u, 11u, PortraitPaletteBank::FaceRow2},   // 9: CHAR_ID_RYU_PAJAMAS (u=120, v=0,  clut_x=176, y=482)
    {6u, 14u, PortraitPaletteBank::FaceRow2},   // 10: CHAR_ID_WHELP      (u=0,   v=48, clut_x=224, y=482)
    {10u, 15u, PortraitPaletteBank::FrameRow1}, // 11: Alt Rei            (u=160, v=48, clut_x=240, y=481)
}};

// Stored in actor_index / UIArt::Portraits / kChromeSlots order:
// Ryu (young), Nina (young), Rei, Teepo, Momo, Peco, Garr.
inline constexpr std::array<PortraitAtlasEntry, 7> kPartyPortraitAtlas{{
    kRetailPortraitAtlas[0],
    kRetailPortraitAtlas[1],
    kRetailPortraitAtlas[4],
    kRetailPortraitAtlas[3],
    kRetailPortraitAtlas[5],
    kRetailPortraitAtlas[6],
    kRetailPortraitAtlas[2],
}};

static_assert(kPartyPortraitAtlas[1] == PortraitAtlasEntry{7u, 15u, PortraitPaletteBank::FaceRow2});
static_assert(kPartyPortraitAtlas[4] == PortraitAtlasEntry{1u, 0u, PortraitPaletteBank::FaceRow2});
static_assert(kPartyPortraitAtlas[5] == PortraitAtlasEntry{8u, 13u, PortraitPaletteBank::FrameRow1});
static_assert(kPartyPortraitAtlas[6] == PortraitAtlasEntry{2u, 2u, PortraitPaletteBank::FaceRow2});

inline RenderImage DecodePortrait(const WordGrid& face_tex, Span<u16> frame_palette, Span<u16> face_palette,
                                  PortraitAtlasEntry entry) {
    const auto colors = entry.bank == PortraitPaletteBank::FrameRow1 ? frame_palette : face_palette;
    return Region({face_tex, colors, kBpp4}, entry.clut_index, (entry.slot % kFaceCols) * kFaceWidth,
                  (entry.slot / kFaceCols) * kFaceHeight, kFaceWidth, kFaceHeight);
}

void DecodeMenuChrome(std::vector<RenderImage>& art, const EmiArchive& start, const WordGrid& font,
                      Span<u16> text_colors, Span<u16> frame_colors, Span<u16> face_colors);

} // namespace bof3::assets::import::ui_assets
