#include "../../src/ui_assets.hpp"

#include <content/retail/texture.hpp>
#include <foundation/base/bytes.hpp>

#include "area_sprites.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <utility>

namespace {

using namespace bof3::legacy;
using namespace content::retail;
using bof3::UiArt;
using engine::sim::RenderImage;

WordGrid texture(const EmiArchive& archive, u32 upload) {
    return parse_texture(upload, entry(archive, upload, 3)).image;
}

std::vector<u16> palette(const EmiArchive& archive, u32 address) {
    return parse_palette(address, entry(archive, address)).colors;
}

struct Sheet {
    const WordGrid& grid;
    Span<u16> colors;
    u32 bits;

    u16 sample(u32 x, u32 y, u32 clut) const {
        const u32 pixels = 16 / bits;
        if (x / pixels >= grid.width || y >= grid.height) throw std::runtime_error("invalid UI texture coordinates");
        const auto word = u32{grid.words[usize{y} * grid.width + x / pixels]};
        const auto count = 1u << bits;
        const auto index = clut * count + ((word >> (x % pixels * bits)) & (count - 1));
        if (index >= colors.size()) throw std::runtime_error("missing UI palette");
        return colors[index];
    }
};

RenderImage decode(u32 width, u32 height, const auto& sample) {
    RenderImage image{};
    image.width = width;
    image.height = height;
    image.rgba.resize(usize{width} * height * 4);
    for (u32 y = 0; y < height; ++y) {
        for (u32 x = 0; x < width; ++x) {
            const u32 color = sample(x, y);
            if (color == 0) continue;
            const auto offset = (usize{y} * width + x) * 4;
            for (u32 k = 0; k < 3; ++k)
                image.rgba[offset + k] = static_cast<byte>(((color >> (k * 5)) & 31u) * 255 / 31);
            image.rgba[offset + 3] = byte{255};
        }
    }
    return image;
}

RenderImage region(Sheet sheet, u32 clut, u32 left, u32 top, u32 width, u32 height) {
    return decode(width, height, [&](u32 x, u32 y) { return sheet.sample(left + x, top + y, clut); });
}

void title(std::vector<RenderImage>& art, const DiscCueReader& disc) {
    const auto demo = read_archive(disc, "bin/etc/demo.emi");
    const auto colors = palette(demo, 0x80034000);
    const auto letters = texture(demo, 0x12080400);
    const auto number = texture(demo, 0x16080400);
    const auto credits = texture(demo, 0x1a080400);
    const auto background = texture(demo, 0x0a001000);

    // The mural spans four 8-bit pages, each with a separate CLUT.
    art[std::to_underlying(UiArt::Mural)] =
        decode(1024, 192, [&](u32 x, u32 y) { return Sheet{background, colors, 8}.sample(x, y, 3 + x / 256); });
    // Both wide logo layers wrap their right ends into unused space below the first strip.
    art[std::to_underlying(UiArt::Numeral)] = decode(288, 160, [&](u32 x, u32 y) -> u16 {
        const Sheet sheet{number, colors, 8};
        if (x < 240) return sheet.sample(x, y, 1);
        return y < 112 ? 0 : sheet.sample(x - 240, y + 48, 1);
    });
    art[std::to_underlying(UiArt::Wordmark)] = decode(320, 128, [&](u32 x, u32 y) {
        const Sheet sheet{letters, colors, 8};
        return x < 224 ? sheet.sample(x, y, 0) : sheet.sample(x - 224, y + 128, 0);
    });
    // Title credits/prompt strips live on the 8-bit credits page with CLUT 2 (VRAM row 486).
    art[std::to_underlying(UiArt::PressStart)] = region({credits, colors, 8}, 2, 0, 0, 224, 16);
    art[std::to_underlying(UiArt::Copyright)] = region({credits, colors, 8}, 2, 0, 16, 160, 16);
    art[std::to_underlying(UiArt::CopyrightLine2)] = decode(304, 16, [&](u32 x, u32 y) {
        return Sheet{credits, colors, 8}.sample(x < 160 ? x : x - 160, x < 160 ? 32 + y : 48 + y, 2);
    });
}

void fishing(std::vector<RenderImage>& art, const DiscCueReader& disc) {
    const auto area = read_archive(disc, "bin/world00/area030.emi");
    const auto album = texture(area, 0x0a081000);
    const auto colors = palette(area, 0x80033e00);
    const auto data = entry(area, 0x801d0c00);
    if (data.size() < 0x121f4) throw std::runtime_error("truncated fishing sprites");
    const AreaSprites actors(area);
    // Species and lures refer to area actor IDs in the USA fishing overlay.
    for (u32 i = 0; i < 23; ++i) {
        art[std::to_underlying(UiArt::FishCards) + i] =
            region({album, colors, 4}, 128 + i, 1792 + i % 4 * 64, i / 4 * 40, 64, 40);
        const auto id = foundation::base::load_le<u16>(data.data() + 0x11eb8 + i * 36 + 18);
        // Keep the airborne portion of the jump.
        for (u32 f = 0; f < 4; ++f)
            art[std::to_underlying(UiArt::Fish) + i * 4 + f] = actors.render(id, 0, false, 5 + f);
    }
    for (u32 i = 0; i < 18; ++i) {
        const auto id = foundation::base::load_le<u16>(data.data() + 0x11d50 + i * 20 + 12);
        for (u32 f = 0; f < 4; ++f) art[std::to_underlying(UiArt::Lures) + i * 4 + f] = actors.render(id, 0, false, f);
    }
    // Only the first six drawing frames belong to Ryu. Later cells are individual line tips.
    for (u32 f = 0; f < 6; ++f) art[std::to_underlying(UiArt::Angler) + f] = actors.render(71, 2, false, f);
    art[std::to_underlying(UiArt::Angler) + 6] = actors.render(71);
}

void village_and_shisu(std::vector<RenderImage>& art, const DiscCueReader& disc) {
    const AreaSprites village(read_archive(disc, "bin/world04/area175.emi"));
    constexpr std::array<u16, 7> fairies{390, 391, 392, 732, 733, 734, 735};
    for (usize i = 0; i < fairies.size(); ++i)
        for (usize f = 0; f < 6; ++f)
            art[std::to_underlying(UiArt::Fairies) + i * 6 + f] = village.render(fairies[i], 1, false, f);
    const AreaSprites kitchen(read_archive(disc, "bin/world03/area130.emi"));
    art[std::to_underlying(UiArt::Chef)] = kitchen.render(502);
    for (u32 i = 0; i < 3; ++i) art[std::to_underlying(UiArt::Shisu) + i] = kitchen.render(677, i);
}

void village_menu(std::vector<RenderImage>& art, const DiscCueReader& disc) {
    const auto casino = read_archive(disc, "bin/etc/commu02.emi");
    const auto cards = texture(casino, 0x1c080200);
    const auto card_colors = palette(casino, 0x80035700);
    for (u32 i = 0; i < 10; ++i)
        art[std::to_underlying(UiArt::Cards) + i] = region({cards, card_colors, 4}, 0, i % 8 * 32, i / 8 * 40, 32, 40);

    const auto village = read_archive(disc, "bin/etc/commu01.emi");
    const auto buttons = texture(village, 0x1c080200);
    const auto button_colors = palette(village, 0x80033c00);
    const Sheet icons{buttons, button_colors, 4};
    const auto menu = entry(village, 0x801d0c00);
    // Hunt, Clear and Build are six-byte UV records preceding the menu labels.
    if (menu.size() < 0x4104) throw std::runtime_error("truncated village button directory");
    const auto jobs = std::to_underlying(UiArt::Jobs);
    for (u32 i = 0; i < 3; ++i) {
        const auto row = menu.subspan(0x40f2 + i * 6, 6);
        art[jobs + i] = region(icons, 1, std::to_integer<u32>(row[0]), std::to_integer<u32>(row[1]), 40, 16);
    }
    // COMMU01 maps its label directory to a row of badges. The Inn uses a wider wordmark below it.
    for (u32 i = 0; i < 10; ++i) {
        const auto badge = std::to_integer<u32>(menu[0x4038 + i]);
        art[jobs + 3 + i] =
            badge == 11 ? region(icons, 1, 32, 240, 32, 16) : region(icons, 1, 80 + badge * 16, 224, 16, 16);
    }
}

void desert(std::vector<RenderImage>& art, const DiscCueReader& disc) {
    const auto area = read_archive(disc, "bin/world04/area189.emi");
    const auto sky = texture(area, 0x0a081000);
    const auto colors = palette(area, 0x80033e00);
    // The second page holds the daytime sky, the night sky and the horizon silhouettes.
    const Sheet page{sky, colors, 8};
    art[std::to_underlying(UiArt::Night)] = region(page, 4, 256, 96, 256, 88);
    art[std::to_underlying(UiArt::Dunes)] = region(page, 4, 336, 192, 80, 20);

    auto walk = AreaSprites(area).animation(680, 1);
    const auto start = std::to_underlying(UiArt::Traveler);
    if (walk.frames.size() != 6) throw std::runtime_error("invalid desert walk cycle");
    for (usize i = 0; i < walk.frames.size(); ++i) art[start + i] = std::move(walk.frames[i]);
}

void well(std::vector<RenderImage>& art, const DiscCueReader& disc) {
    const AreaSprites actors(read_archive(disc, "bin/world01/area068.emi"));
    const auto first = std::to_underlying(UiArt::Well);
    art[first] = actors.render(708, 8);
    for (u32 i = 0; i < 3; ++i) art[first + 1 + i] = actors.render(708, 9, false, i);
    art[first + 4] = actors.render(708, 12);
}

// The field overlay stores each panel as a CLUT, four XYZ triples, a normal
// and four UV pairs. Bake its isometric view once for the fixed opening shots.
struct Corner {
    f32 x, y, depth, u, v;
};

RenderImage model(const EmiArchive& area, usize offset, usize count, bool front_only) {
    const auto data = entry(area, 0x801f2c00);
    if (data.size() < offset + 40 * count) throw std::runtime_error("truncated area model");
    const auto grid = texture(area, 0x0a081000);
    const auto colors = palette(area, 0x80033e00);
    const Sheet page{grid, colors, 4};
    struct Face {
        u32 clut;
        std::array<Corner, 4> corners;
    };
    std::vector<Face> faces;
    f32 left = 0;
    f32 right = 0;
    f32 top = 0;
    f32 bottom = 0;
    for (usize i = 0; i < count; ++i) {
        const auto* panel = data.data() + offset + 40 * i;
        const auto coord = [&](usize at) {
            return static_cast<f32>(static_cast<i16>(foundation::base::load_le<u16>(panel + at)));
        };
        // Leave the cage open behind the whelp so it shows through the bars.
        if (front_only && (-coord(26) - coord(28) <= coord(30) ||
                           (coord(6) == 0 && coord(12) == 0 && coord(18) == 0 && coord(24) == 0)))
            continue;
        auto& face = faces.emplace_back();
        face.clut = foundation::base::load_le<u16>(panel);
        for (usize j = 0; j < 4; ++j) {
            const auto x = coord(2 + 6 * j);
            const auto y = coord(4 + 6 * j);
            const auto z = coord(6 + 6 * j);
            auto& point = face.corners[j];
            point = {(y - x) * .5f, (2 * z - x - y) * .25f, -x - y - z,
                     static_cast<f32>(std::to_integer<u8>(panel[32 + 2 * j])),
                     static_cast<f32>(std::to_integer<u8>(panel[33 + 2 * j]))};
            left = std::min(left, point.x);
            right = std::max(right, point.x);
            top = std::min(top, point.y);
            bottom = std::max(bottom, point.y);
        }
    }
    if (right <= left || bottom <= top || right - left > 512 || bottom - top > 512)
        throw std::runtime_error("invalid area model bounds");
    return decode(static_cast<u32>(right - left), static_cast<u32>(bottom - top), [&](u32 x, u32 y) {
        const auto px = left + static_cast<f32>(x) + .5f;
        const auto py = top + static_cast<f32>(y) + .5f;
        f32 nearest = -100000;
        u16 color = 0;
        for (const auto& face : faces) {
            for (usize i = 0; i < 2; ++i) {
                const auto& a = face.corners[i];
                const auto& b = face.corners[i + 1];
                const auto& c = face.corners[i + 2];
                const auto det = (b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x);
                if (det == 0) continue;
                const auto s = ((px - a.x) * (c.y - a.y) - (py - a.y) * (c.x - a.x)) / det;
                const auto t = ((py - a.y) * (b.x - a.x) - (px - a.x) * (b.y - a.y)) / det;
                if (s < 0 || t < 0 || s + t > 1) continue;
                const auto depth = a.depth + s * (b.depth - a.depth) + t * (c.depth - a.depth);
                if (depth <= nearest) continue;
                const auto u = static_cast<u32>(std::lround(a.u + s * (b.u - a.u) + t * (c.u - a.u)));
                const auto v = static_cast<u32>(std::lround(a.v + s * (b.v - a.v) + t * (c.v - a.v)));
                // VRAM (704,256) lies 384 words into the stage upload.
                const auto sample = page.sample(1536 + u, v, face.clut);
                if (!sample) continue;
                nearest = depth;
                color = sample;
            }
        }
        return color;
    });
}

void menu_chrome(std::vector<RenderImage>& art, const EmiArchive& start, const WordGrid& font, Span<u16> text_colors,
                 Span<u16> frame_colors, Span<u16> face_colors) {
    // UI_WindowDraw tiles the 16x16 stone swatch at (0, 240) of FONT_TPAGE using opaque 4-bit CLUTs
    // (style * 2) in palette row 1 (0x80033a00) for retail styles 0..3; style 4 reuses CLUT 2 so it
    // never samples the unrelated icon palette at CLUT 8.
    art[std::to_underlying(UiArt::Window)] = decode(80, 16, [&](u32 x, u32 y) {
        const u32 style = x / 16u;
        const u32 clut = style < 4u ? style * 2u : 2u;
        return Sheet{font, frame_colors, 4}.sample(x % 16u, 240u + y, clut);
    });

    // UI_WindowDrawFrame/UI_WindowDrawOutline read UI_WINDOW_COLOR((style << 6) | 0x20) from
    // g_AreaPaletteArena[1][4] (0x80033a00, entry 4 of CLUT style * 2 + 1) for the 3D bevel color.
    art[std::to_underlying(UiArt::StyleColors)] = decode(5, 1, [&](u32 x, u32) -> u16 {
        const u32 idx = x < 4u ? (x * 2u + 1u) * 16u + 4u : 2u * 16u + 4u;
        return idx < frame_colors.size() ? frame_colors[idx] : u16{0};
    });

    // UI_IconDraw reads 8x8 UI icons along row 248 of FONT_TPAGE starting at x = 56, using CLUT 14
    // (224, STAGE_PALETTE_Y) for icon IDs 1, 3, 15 and CLUT 12 (192, STAGE_PALETTE_Y) otherwise.
    const Sheet font_sheet{font, text_colors, 4};
    for (u32 i = 0; i < 16u; ++i) {
        const u32 clut = (i == 1u || i == 3u || i == 15u) ? 14u : 12u;
        art[std::to_underlying(UiArt::Icons8) + i] = region(font_sheet, clut, 56u + i * 8u, 248u, 8u, 8u);
    }

    // Menu_DrawWindowFrame and Menu_DrawClutStrip source from VRAM page (832, 256) uploaded by
    // start.emi at 0x1a080200, paired with CLUT 11 of 0x80033a00 for ornate frames and CLUTs 3/5/4/6
    // of 0x80033c00 for the four full-height menu tapestry backdrops.
    const auto menu_page = texture(start, 0x1a080200);
    const Sheet frame_sheet{menu_page, frame_colors, 4};
    const auto corners = std::to_underlying(UiArt::FrameCorners);
    art[corners + 0u] = region(frame_sheet, 11u, 96u, 152u, 16u, 16u);
    art[corners + 1u] = region(frame_sheet, 11u, 120u, 152u, 16u, 16u);
    art[corners + 2u] = region(frame_sheet, 11u, 136u, 152u, 16u, 16u);
    art[corners + 3u] = region(frame_sheet, 11u, 160u, 152u, 16u, 16u);

    const auto edges = std::to_underlying(UiArt::FrameEdges);
    art[edges + 0u] = region(frame_sheet, 11u, 112u, 152u, 8u, 8u);
    art[edges + 1u] = region(frame_sheet, 11u, 152u, 160u, 8u, 8u);
    art[edges + 2u] = region(frame_sheet, 11u, 176u, 152u, 8u, 8u);
    art[edges + 3u] = region(frame_sheet, 11u, 176u, 160u, 8u, 8u);

    struct Cell {
        u8 u, v, w, h;
    };
    constexpr std::array<Cell, 43> strip_cells{{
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
    constexpr std::array<u8, 76> strip_entries{{
        0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x04, 0x05, 0x06, 0x07, 0x08, 0x01, 0x0B, 0x03, 0x04, 0x05,
        0x0A, 0x05, 0x0C, 0x07, 0x08, 0x09, 0x0D, 0x0E, 0x0D, 0x0E, 0x11, 0x12, 0x13, 0x14, 0x15, 0x16,
        0x0F, 0x10, 0x0E, 0x11, 0x12, 0x13, 0x14, 0x15, 0x16, 0x17, 0x19, 0x18, 0x19, 0x1A, 0x1B, 0x1C,
        0x1D, 0x1E, 0x20, 0x21, 0x1A, 0x1B, 0x1F, 0x1A, 0x1B, 0x1C, 0x1E, 0x20, 0x29, 0x22, 0x23, 0x24,
        0x25, 0x26, 0x27, 0x28, 0x22, 0x23, 0x24, 0x25, 0x26, 0x27, 0x28, 0x2A,
    }};
    constexpr std::array<u8, 4> strip_starts{{0x00, 0x16, 0x2A, 0x3C}};
    constexpr std::array<u32, 4> strip_cluts{{3u, 5u, 4u, 6u}};
    const Sheet backdrop_sheet{menu_page, face_colors, 4};
    for (u32 style = 0; style < 4u; ++style) {
        RenderImage strip{};
        strip.width = 64u;
        strip.height = 240u;
        strip.rgba.resize(usize{64u} * 240u * 4u);
        usize pos = strip_starts[style];
        for (u32 pair = 0; pair < 2u; ++pair) {
            u32 y = 0u;
            while (y < 240u && pos < strip_entries.size()) {
                const auto& cell = strip_cells[strip_entries[pos++]];
                for (u32 dy = 0; dy < cell.h && y + dy < 240u; ++dy) {
                    for (u32 dx = 0; dx < cell.w; ++dx) {
                        const u32 color = backdrop_sheet.sample(cell.u + dx, cell.v + dy, strip_cluts[style]);
                        if (color == 0u) continue;
                        const usize dst = (usize{y + dy} * 64u + pair * 32u + dx) * 4u;
                        for (u32 k = 0; k < 3u; ++k)
                            strip.rgba[dst + k] = static_cast<byte>(((color >> (k * 5u)) & 31u) * 255u / 31u);
                        strip.rgba[dst + 3u] = byte{255};
                    }
                }
                y += cell.h;
            }
        }
        art[std::to_underlying(UiArt::MenuBackdrop) + style] = std::move(strip);
    }
}

std::vector<RenderImage> load_art(const DiscCueReader& disc) {
    std::vector<RenderImage> art(std::to_underlying(UiArt::Count));
    title(art, disc);
    const auto start = read_archive(disc, "bin/etc/start.emi");
    const auto options = texture(start, 0x1c000200);
    const auto option_colors = palette(start, 0x80033e00);
    const Sheet labels{options, option_colors, 4};
    art[std::to_underlying(UiArt::NewGame)] = region(labels, 2, 0, 0, 128, 16);
    art[std::to_underlying(UiArt::LoadGame)] = region(labels, 2, 0, 16, 144, 16);

    const auto first = read_archive(disc, "bin/etc/first.emi");
    const auto font = texture(first, 0x1e000200);
    const auto text_colors = palette(first, 0x80033800);
    art[std::to_underlying(UiArt::Cursor)] = region({font, text_colors, 4}, 2, 204, 156, 24, 12);
    art[std::to_underlying(UiArt::Trademark)] = region({font, text_colors, 4}, 0, 96, 60, 12, 10);
    // Palette 7 omits the drop shadow, preserving the counters of dark glyphs on selected rows.
    art[std::to_underlying(UiArt::Latin)] = decode(
        248, 72, [&](u32 x, u32 y) { return Sheet{font, text_colors, 4}.sample(x, 72 + y % 36, y < 36 ? 0 : 7); });
    const auto commands = texture(first, 0x080f0201);
    for (u32 i = 0; i < 14; ++i)
        art[std::to_underlying(UiArt::Commands) + i] =
            region({commands, text_colors, 4}, 8 + i / 7, i % 7 * 24, 0, 24, 24);

    const auto frame_colors = palette(first, 0x80033a00);
    const auto faces = texture(first, 0x1c080200);
    const auto face_colors = palette(first, 0x80033c00);
    menu_chrome(art, start, font, text_colors, frame_colors, face_colors);
    // Stored in actor_index order: Ryu, Nina, Rei, Teepo, Momo, Peco, Garr.
    struct Face {
        u32 slot;
        u32 clut;
    };
    constexpr std::array<Face, 7> party{{{3, 11}, {9, 15}, {5, 13}, {4, 12}, {1, 1}, {8, 14}, {2, 10}}};
    usize face = std::to_underlying(UiArt::Portraits);
    for (const auto [slot, clut] : party)
        art[face++] = region({faces, face_colors, 4}, clut, slot % 6 * 40, slot / 6 * 48, 40, 48);
    fishing(art, disc);
    village_and_shisu(art, disc);
    village_menu(art, disc);
    desert(art, disc);
    well(art, disc);
    const auto mine = read_archive(disc, "bin/world00/area024.emi");
    const auto train = read_archive(disc, "bin/world00/area025.emi");
    art[std::to_underlying(UiArt::Chrysm)] = model(mine, 0x21bc, 27, false);
    art[std::to_underlying(UiArt::Cage)] = model(train, 0xc4c, 6, true);
    art[std::to_underlying(UiArt::Car)] = model(train, 0x33c, 28, false);
    return art;
}

} // namespace

namespace bof3::legacy {
std::vector<engine::sim::RenderImage> load_art_catalog(const DiscCueReader& disc) {
    return load_art(disc);
}
} // namespace bof3::legacy

extern "C" bool engine_load_art(const char* source, std::vector<engine::sim::RenderImage>* out,
                                engine::core::Str* error) {
    return bof3::legacy::load_catalog(source, out, error, load_art);
}
