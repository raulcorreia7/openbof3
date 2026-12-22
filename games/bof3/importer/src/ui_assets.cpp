#include <engine/base/bytes.hpp>

#include "ui_assets_internal.hpp"

#include <array>
#include <utility>

namespace {

using namespace bof3::importer;
using namespace bof3::importer::ui_assets;
using bof3::UIArt;
using sim::RenderImage;

constexpr usize kFishingDataMinSize = 0x121f4u;
constexpr usize kFishRecordOffset = 0x11eb8u;
constexpr usize kFishRecordStride = 36u;
constexpr usize kLureRecordOffset = 0x11d50u;
constexpr usize kLureRecordStride = 20u;
constexpr usize kVillageButtonDirMinSize = 0x4104u;
constexpr usize kVillageJobUvOffset = 0x40f2u;
constexpr usize kVillageBadgeOffset = 0x4038u;

void title(std::vector<RenderImage>& art, const CatalogSource& disc) {
    const auto demo = read_archive(disc, "bin/etc/demo.emi");
    const auto colors = palette(demo, 0x80034000u);
    const auto letters = texture(demo, 0x12080400u);
    const auto number = texture(demo, 0x16080400u);
    const auto credits = texture(demo, 0x1a080400u);
    const auto background = texture(demo, 0x0a001000u);

    // The mural spans four 8-bit pages, each with a separate CLUT.
    art[std::to_underlying(UIArt::Mural)] =
        decode(1024u, 192u, [&](u32 x, u32 y) { return Sheet{background, colors, 8u}.sample(x, y, 3u + x / 256u); });
    // Both wide logo layers wrap their right ends into unused space below the first strip.
    art[std::to_underlying(UIArt::Numeral)] = decode(288u, 160u, [&](u32 x, u32 y) -> u16 {
        const Sheet sheet{number, colors, 8u};
        if (x < 240u) return sheet.sample(x, y, 1u);
        return y < 112u ? u16{0} : sheet.sample(x - 240u, y + 48u, 1u);
    });
    art[std::to_underlying(UIArt::Wordmark)] = decode(320u, 128u, [&](u32 x, u32 y) {
        const Sheet sheet{letters, colors, 8u};
        return x < 224u ? sheet.sample(x, y, 0u) : sheet.sample(x - 224u, y + 128u, 0u);
    });
    // Title credits/prompt strips live on the 8-bit credits page with CLUT 2 (VRAM row 486).
    art[std::to_underlying(UIArt::PressStart)] = region({credits, colors, 8u}, 2u, 0u, 0u, 224u, 16u);
    art[std::to_underlying(UIArt::Copyright)] = region({credits, colors, 8u}, 2u, 0u, 16u, 160u, 16u);
    art[std::to_underlying(UIArt::CopyrightLine2)] = decode(304u, 16u, [&](u32 x, u32 y) {
        return Sheet{credits, colors, 8u}.sample(x < 160u ? x : x - 160u, x < 160u ? 32u + y : 48u + y, 2u);
    });
}

void fishing(std::vector<RenderImage>& art, const CatalogSource& disc) {
    const auto area = read_archive(disc, "bin/world00/area030.emi");
    const auto album = texture(area, 0x0a081000u);
    const auto colors = palette(area, 0x80033e00u);
    const auto data = entry(area, 0x801d0c00u);
    if (data.size() < kFishingDataMinSize) throw std::runtime_error("truncated fishing sprites");
    const AreaSprites actors(area);
    // Species and lures refer to area actor IDs in the USA fishing overlay.
    for (u32 i = 0; i < 23u; ++i) {
        art[std::to_underlying(UIArt::FishCards) + i] =
            region({album, colors, 4u}, 128u + i, 1792u + i % 4u * 64u, i / 4u * 40u, 64u, 40u);
        const auto id = core::load_le<u16>(data.data() + kFishRecordOffset + i * kFishRecordStride + 18u);
        // Keep the airborne portion of the jump.
        for (u32 f = 0; f < 4u; ++f) {
            art[std::to_underlying(UIArt::Fish) + i * 4u + f] = actors.render(id, 0u, false, 5u + f);
        }
    }
    for (u32 i = 0; i < 18u; ++i) {
        const auto id = core::load_le<u16>(data.data() + kLureRecordOffset + i * kLureRecordStride + 12u);
        for (u32 f = 0; f < 4u; ++f) {
            art[std::to_underlying(UIArt::Lures) + i * 4u + f] = actors.render(id, 0u, false, f);
        }
    }
    // Only the first six drawing frames belong to Ryu. Later cells are individual line tips.
    for (u32 f = 0; f < 6u; ++f) art[std::to_underlying(UIArt::Angler) + f] = actors.render(71u, 2u, false, f);
    art[std::to_underlying(UIArt::Angler) + 6u] = actors.render(71u);
}

void village_and_shisu(std::vector<RenderImage>& art, const CatalogSource& disc) {
    const AreaSprites village(read_archive(disc, "bin/world04/area175.emi"));
    constexpr std::array<u16, 7> kFairies{390u, 391u, 392u, 732u, 733u, 734u, 735u};
    for (usize i = 0; i < kFairies.size(); ++i) {
        for (usize f = 0; f < 6u; ++f) {
            art[std::to_underlying(UIArt::Fairies) + i * 6u + f] = village.render(kFairies[i], 1u, false, f);
        }
    }
    const AreaSprites kitchen(read_archive(disc, "bin/world03/area130.emi"));
    art[std::to_underlying(UIArt::Chef)] = kitchen.render(502u);
    for (u32 i = 0; i < 3u; ++i) art[std::to_underlying(UIArt::Shisu) + i] = kitchen.render(677u, i);
}

void village_menu(std::vector<RenderImage>& art, const CatalogSource& disc) {
    const auto casino = read_archive(disc, "bin/etc/commu02.emi");
    const auto cards = texture(casino, 0x1c080200u);
    const auto card_colors = palette(casino, 0x80035700u);
    for (u32 i = 0; i < 10u; ++i) {
        art[std::to_underlying(UIArt::Cards) + i] =
            region({cards, card_colors, 4u}, 0u, i % 8u * 32u, i / 8u * 40u, 32u, 40u);
    }

    const auto village = read_archive(disc, "bin/etc/commu01.emi");
    const auto buttons = texture(village, 0x1c080200u);
    const auto button_colors = palette(village, 0x80033c00u);
    const Sheet icons{buttons, button_colors, 4u};
    const auto menu = entry(village, 0x801d0c00u);
    // Hunt, Clear and Build are six-byte UV records preceding the menu labels.
    if (menu.size() < kVillageButtonDirMinSize) throw std::runtime_error("truncated village button directory");
    const auto jobs = std::to_underlying(UIArt::Jobs);
    for (u32 i = 0; i < 3u; ++i) {
        const auto row = menu.subspan(kVillageJobUvOffset + i * 6u, 6u);
        art[jobs + i] = region(icons, 1u, std::to_integer<u32>(row[0]), std::to_integer<u32>(row[1]), 40u, 16u);
    }
    // COMMU01 maps its label directory to a row of badges. The Inn uses a wider wordmark below it.
    for (u32 i = 0; i < 10u; ++i) {
        const auto badge = std::to_integer<u32>(menu[kVillageBadgeOffset + i]);
        art[jobs + 3u + i] = badge == 11u ? region(icons, 1u, 32u, 240u, 32u, 16u)
                                          : region(icons, 1u, 80u + badge * 16u, 224u, 16u, 16u);
    }
}

void desert(std::vector<RenderImage>& art, const CatalogSource& disc) {
    const auto area = read_archive(disc, "bin/world04/area189.emi");
    const auto sky = texture(area, 0x0a081000u);
    const auto colors = palette(area, 0x80033e00u);
    // The second page holds the daytime sky, the night sky and the horizon silhouettes.
    const Sheet page{sky, colors, 8u};
    art[std::to_underlying(UIArt::Night)] = region(page, 4u, 256u, 96u, 256u, 88u);
    art[std::to_underlying(UIArt::Dunes)] = region(page, 4u, 336u, 192u, 80u, 20u);

    auto walk = AreaSprites(area).animation(680u, 1u);
    const auto start = std::to_underlying(UIArt::Traveler);
    if (walk.frames.size() != 6u) throw std::runtime_error("invalid desert walk cycle");
    for (usize i = 0; i < walk.frames.size(); ++i) art[start + i] = std::move(walk.frames[i]);
}

void well(std::vector<RenderImage>& art, const CatalogSource& disc) {
    const AreaSprites actors(read_archive(disc, "bin/world01/area068.emi"));
    const auto first = std::to_underlying(UIArt::Well);
    art[first] = actors.render(708u, 8u);
    for (u32 i = 0; i < 3u; ++i) art[first + 1u + i] = actors.render(708u, 9u, false, i);
    art[first + 4u] = actors.render(708u, 12u);
}

std::vector<RenderImage> load_art(const CatalogSource& disc) {
    std::vector<RenderImage> art(std::to_underlying(UIArt::Count));
    title(art, disc);
    const auto start = read_archive(disc, "bin/etc/start.emi");
    const auto options = texture(start, 0x1c000200u);
    const auto option_colors = palette(start, 0x80033e00u);
    const Sheet labels{options, option_colors, 4u};
    art[std::to_underlying(UIArt::NewGame)] = region(labels, 2u, 0u, 0u, 128u, 16u);
    art[std::to_underlying(UIArt::LoadGame)] = region(labels, 2u, 0u, 16u, 144u, 16u);

    const auto first = read_archive(disc, "bin/etc/first.emi");
    const auto font = texture(first, 0x1e000200u);
    const auto text_colors = palette(first, 0x80033800u);
    art[std::to_underlying(UIArt::Cursor)] = region({font, text_colors, 4u}, 2u, 204u, 156u, 24u, 12u);
    art[std::to_underlying(UIArt::Trademark)] = region({font, text_colors, 4u}, 0u, 96u, 60u, 12u, 10u);
    // Palette 7 omits the drop shadow, preserving the counters of dark glyphs on selected rows.
    art[std::to_underlying(UIArt::Latin)] = decode(248u, 72u, [&](u32 x, u32 y) {
        return Sheet{font, text_colors, 4u}.sample(x, 72u + y % 36u, y < 36u ? 0u : 7u);
    });
    const auto commands = texture(first, 0x080f0201u);
    for (u32 i = 0; i < 14u; ++i) {
        art[std::to_underlying(UIArt::Commands) + i] =
            region({commands, text_colors, 4u}, 8u + i / 7u, i % 7u * 24u, 0u, 24u, 24u);
    }

    const auto frame_colors = palette(first, 0x80033a00u);
    const auto faces = texture(first, 0x1c080200u);
    const auto face_colors = palette(first, 0x80033c00u);
    decode_menu_chrome(art, start, font, text_colors, frame_colors, face_colors);
    // Stored in actor_index order: Ryu, Nina, Rei, Teepo, Momo, Peco, Garr.
    struct Face {
        u32 slot;
        u32 clut;
    };
    constexpr std::array<Face, 7> kParty{{{3u, 11u}, {9u, 15u}, {5u, 13u}, {4u, 12u}, {1u, 1u}, {8u, 14u}, {2u, 10u}}};
    usize face = std::to_underlying(UIArt::Portraits);
    for (const auto [slot, clut] : kParty) {
        art[face++] = region({faces, face_colors, 4u}, clut, slot % 6u * 40u, slot / 6u * 48u, 40u, 48u);
    }
    fishing(art, disc);
    village_and_shisu(art, disc);
    village_menu(art, disc);
    desert(art, disc);
    well(art, disc);
    return art;
}

} // namespace

namespace bof3::importer {
std::vector<sim::RenderImage> load_art_catalog(const CatalogSource& disc) {
    return load_art(disc);
}
} // namespace bof3::importer

extern "C" bool engine_load_art(const char* source, std::vector<sim::RenderImage>* out, core::Str* error) {
    return bof3::importer::load_catalog(source, out, error, load_art);
}
