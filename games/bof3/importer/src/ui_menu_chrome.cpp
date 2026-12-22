#include "ui_assets_internal.hpp"

#include <array>
#include <utility>

namespace bof3::importer::ui_assets {
namespace {

using bof3::UIArt;

constexpr u32 kWindowStyleCount = 4u;
constexpr u32 kStyleFallbackClut = 2u;
constexpr u32 kIconCount = 16u;
constexpr u32 kFrameClut = 11u;
constexpr u32 kMenuPageUpload = 0x1a080200u;
constexpr u32 kStripWidth = 64u;
constexpr u32 kStripHeight = 240u;
constexpr u32 kStripColumnWidth = 32u;

struct StripCell {
    u8 u;
    u8 v;
    u8 w;
    u8 h;
};

constexpr std::array<StripCell, 43> kStripCells{{
    {0x00, 0x00, 0x20, 0x10}, {0x00, 0x10, 0x20, 0x10}, {0x00, 0x20, 0x20, 0x10}, {0x00, 0x30, 0x20, 0x10},
    {0x00, 0x40, 0x20, 0x20}, {0x00, 0x60, 0x20, 0x20}, {0x20, 0x00, 0x20, 0x10}, {0x20, 0x10, 0x20, 0x10},
    {0x20, 0x20, 0x20, 0x10}, {0x20, 0x30, 0x20, 0x10}, {0x20, 0x40, 0x20, 0x20}, {0x20, 0x60, 0x20, 0x10},
    {0x20, 0x70, 0x20, 0x10}, {0x40, 0x00, 0x20, 0x10}, {0x40, 0x10, 0x20, 0x10}, {0x40, 0x20, 0x20, 0x10},
    {0x40, 0x30, 0x20, 0x10}, {0x40, 0x40, 0x20, 0x20}, {0x40, 0x60, 0x20, 0x20}, {0x60, 0x00, 0x20, 0x20},
    {0x60, 0x20, 0x20, 0x20}, {0x60, 0x40, 0x20, 0x20}, {0x60, 0x60, 0x20, 0x10}, {0x60, 0x70, 0x20, 0x10},
    {0x80, 0x00, 0x20, 0x10}, {0x80, 0x10, 0x20, 0x10}, {0x80, 0x20, 0x20, 0x20}, {0x80, 0x40, 0x20, 0x20},
    {0x80, 0x60, 0x20, 0x20}, {0xA0, 0x00, 0x20, 0x20}, {0xA0, 0x20, 0x20, 0x20}, {0xA0, 0x40, 0x20, 0x20},
    {0xA0, 0x60, 0x20, 0x10}, {0xA0, 0x70, 0x20, 0x10}, {0xC0, 0x00, 0x20, 0x20}, {0xC0, 0x20, 0x20, 0x20},
    {0xC0, 0x40, 0x20, 0x20}, {0xC0, 0x60, 0x20, 0x20}, {0xE0, 0x00, 0x20, 0x20}, {0xE0, 0x20, 0x20, 0x20},
    {0xE0, 0x40, 0x20, 0x20}, {0xE0, 0x60, 0x20, 0x10}, {0xE0, 0x70, 0x20, 0x10},
}};

constexpr std::array<u8, 76> kStripEntries{{
    0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x04, 0x05, 0x06, 0x07, 0x08, 0x01, 0x0B, 0x03, 0x04, 0x05, 0x0A, 0x05, 0x0C,
    0x07, 0x08, 0x09, 0x0D, 0x0E, 0x0D, 0x0E, 0x11, 0x12, 0x13, 0x14, 0x15, 0x16, 0x0F, 0x10, 0x0E, 0x11, 0x12, 0x13,
    0x14, 0x15, 0x16, 0x17, 0x19, 0x18, 0x19, 0x1A, 0x1B, 0x1C, 0x1D, 0x1E, 0x20, 0x21, 0x1A, 0x1B, 0x1F, 0x1A, 0x1B,
    0x1C, 0x1E, 0x20, 0x29, 0x22, 0x23, 0x24, 0x25, 0x26, 0x27, 0x28, 0x22, 0x23, 0x24, 0x25, 0x26, 0x27, 0x28, 0x2A,
}};

constexpr std::array<u8, kWindowStyleCount> kStripStarts{{0x00, 0x16, 0x2A, 0x3C}};
constexpr std::array<u32, kWindowStyleCount> kStripCluts{{3u, 5u, 4u, 6u}};

void blit_strip_cell(RenderImage& strip, const Sheet& sheet, u32 clut, u32 pair, u32 y, const StripCell& cell) {
    for (u32 dy = 0; dy < cell.h && y + dy < kStripHeight; ++dy) {
        for (u32 dx = 0; dx < cell.w; ++dx) {
            const u32 color = sheet.sample(cell.u + dx, cell.v + dy, clut);
            if (color == 0u) continue;
            const usize dst = (usize{y + dy} * kStripWidth + pair * kStripColumnWidth + dx) * 4u;
            write_rgb555_rgba(strip.rgba, dst, color);
        }
    }
}

RenderImage decode_backdrop_strip(const Sheet& sheet, u32 style) {
    RenderImage strip{};
    strip.width = kStripWidth;
    strip.height = kStripHeight;
    strip.rgba.resize(usize{kStripWidth} * kStripHeight * 4u);
    usize pos = kStripStarts[style];
    for (u32 pair = 0; pair < 2u; ++pair) {
        u32 y = 0u;
        while (y < kStripHeight && pos < kStripEntries.size()) {
            const auto& cell = kStripCells[kStripEntries[pos++]];
            blit_strip_cell(strip, sheet, kStripCluts[style], pair, y, cell);
            y += cell.h;
        }
    }
    return strip;
}

} // namespace

void decode_menu_chrome(std::vector<RenderImage>& art, const EmiArchive& start, const WordGrid& font,
                        Span<u16> text_colors, Span<u16> frame_colors, Span<u16> face_colors) {
    // UI_WindowDraw tiles the 16x16 stone swatch at (0, 240) of FONT_TPAGE using opaque 4-bit CLUTs
    // (style * 2) in palette row 1 (0x80033a00) for retail styles 0..3; style 4 reuses CLUT 2 so it
    // never samples the unrelated icon palette at CLUT 8.
    art[std::to_underlying(UIArt::Window)] = decode(80u, 16u, [&](u32 x, u32 y) {
        const u32 style = x / 16u;
        const u32 clut = style < kWindowStyleCount ? style * 2u : kStyleFallbackClut;
        return Sheet{font, frame_colors, 4u}.sample(x % 16u, 240u + y, clut);
    });

    // UI_WindowDrawFrame/UI_WindowDrawOutline read UI_WINDOW_COLOR((style << 6) | 0x20) from
    // g_AreaPaletteArena[1][4] (0x80033a00, entry 4 of CLUT style * 2 + 1) for the 3D bevel color.
    art[std::to_underlying(UIArt::StyleColors)] = decode(5u, 1u, [&](u32 x, u32) -> u16 {
        const u32 idx = x < kWindowStyleCount ? (x * 2u + 1u) * 16u + 4u : kStyleFallbackClut * 16u + 4u;
        return idx < frame_colors.size() ? frame_colors[idx] : u16{0};
    });

    // UI_IconDraw reads 8x8 UI icons along row 248 of FONT_TPAGE starting at x = 56, using CLUT 14
    // (224, STAGE_PALETTE_Y) for icon IDs 1, 3, 15 and CLUT 12 (192, STAGE_PALETTE_Y) otherwise.
    const Sheet font_sheet{font, text_colors, 4u};
    for (u32 i = 0; i < kIconCount; ++i) {
        const u32 clut = (i == 1u || i == 3u || i == 15u) ? 14u : 12u;
        art[std::to_underlying(UIArt::Icons8) + i] = region(font_sheet, clut, 56u + i * 8u, 248u, 8u, 8u);
    }

    // Menu_DrawWindowFrame and Menu_DrawClutStrip source from VRAM page (832, 256) uploaded by
    // start.emi at 0x1a080200, paired with CLUT 11 of 0x80033a00 for ornate frames and CLUTs 3/5/4/6
    // of 0x80033c00 for the four full-height menu tapestry backdrops.
    const auto menu_page = texture(start, kMenuPageUpload);
    const Sheet frame_sheet{menu_page, frame_colors, 4u};
    const auto corners = std::to_underlying(UIArt::FrameCorners);
    art[corners + 0u] = region(frame_sheet, kFrameClut, 96u, 152u, 16u, 16u);
    art[corners + 1u] = region(frame_sheet, kFrameClut, 120u, 152u, 16u, 16u);
    art[corners + 2u] = region(frame_sheet, kFrameClut, 136u, 152u, 16u, 16u);
    art[corners + 3u] = region(frame_sheet, kFrameClut, 160u, 152u, 16u, 16u);

    const auto edges = std::to_underlying(UIArt::FrameEdges);
    art[edges + 0u] = region(frame_sheet, kFrameClut, 112u, 152u, 8u, 8u);
    art[edges + 1u] = region(frame_sheet, kFrameClut, 152u, 160u, 8u, 8u);
    art[edges + 2u] = region(frame_sheet, kFrameClut, 176u, 152u, 8u, 8u);
    art[edges + 3u] = region(frame_sheet, kFrameClut, 176u, 160u, 8u, 8u);

    const Sheet backdrop_sheet{menu_page, face_colors, 4u};
    for (u32 style = 0; style < kWindowStyleCount; ++style) {
        art[std::to_underlying(UIArt::MenuBackdrop) + style] = decode_backdrop_strip(backdrop_sheet, style);
    }
}

} // namespace bof3::importer::ui_assets
