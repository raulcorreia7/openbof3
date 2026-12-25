#include <engine/core/bytes.hpp>

#include "ui_assets_internal.hpp"

#include <array>
#include <utility>

namespace {

using namespace bof3::assets::import;
using namespace bof3::assets::import::ui_assets;
using bof3::UIArt;
using sim::RenderImage;

constexpr usize kFishingDataMinSize = 0x121f4u;
constexpr usize kFishRecordOffset = 0x11eb8u;
constexpr usize kFishRecordStride = 36u;
constexpr usize kFishActorIdOffset = 18u;
constexpr usize kLureRecordOffset = 0x11d50u;
constexpr usize kLureRecordStride = 20u;
constexpr usize kLureActorIdOffset = 12u;
constexpr usize kVillageButtonDirMinSize = 0x4104u;
constexpr usize kVillageJobUvOffset = 0x40f2u;
constexpr usize kVillageJobUvStride = 6u;
constexpr usize kVillageBadgeOffset = 0x4038u;

struct TitleSpec {
    u32 mural_w = 1024u, mural_h = 192u, mural_page_w = 256u, mural_clut_base = 3u;
    u32 num_w = 288u, num_h = 160u, num_split_x = 240u, num_cut_y = 112u, num_wrap_y = 48u;
    u32 wm_w = 320u, wm_h = 128u, wm_split_x = 224u;
    u32 cred_clut = 2u, prompt_w = 224u, cred_w = 160u, cred_h = 16u;
    u32 cred2_w = 304u, cred2_y1 = 32u, cred2_y2 = 48u;
};
constexpr TitleSpec kTitle{};

struct FishSpec {
    u32 count = 23u, frames = 4u, jump_start = 5u, lure_count = 18u, angler_frames = 6u;
    u32 card_clut_base = 128u, card_x0 = 1792u, card_cols = 4u, card_w = 64u, card_h = 40u;
    u16 angler_actor = 71u;
};
constexpr FishSpec kFish{};

struct VillageSpec {
    u32 fairy_frames = 6u, shisu_poses = 3u, card_count = 10u, card_cols = 8u, card_w = 32u, card_h = 40u;
    u32 job_count = 3u, job_w = 40u, job_h = 16u, badge_count = 10u, inn_badge = 11u;
    u32 inn_x = 32u, inn_y = 240u, inn_w = 32u, badge_x0 = 80u, badge_y = 224u, badge_size = 16u;
    u16 chef_actor = 502u, shisu_actor = 677u;
};
constexpr VillageSpec kVillage{};

struct RegionSpec {
    u32 clut, x, y, w, h;
};
constexpr RegionSpec kNight{4u, 256u, 96u, 256u, 88u};
constexpr RegionSpec kDunes{4u, 336u, 192u, 80u, 20u};
constexpr RegionSpec kNewGame{2u, 0u, 0u, 128u, 16u};
constexpr RegionSpec kLoadGame{2u, 0u, 16u, 144u, 16u};
constexpr RegionSpec kCursor{2u, 204u, 156u, 24u, 12u};
constexpr RegionSpec kTrademark{0u, 96u, 60u, 12u, 10u};
constexpr u16 kTravelerActor = 680u;
constexpr usize kTravelerWalkFrames = 6u;
constexpr u16 kWellActor = 708u;
constexpr usize kWellFirstPose = 8u;
constexpr usize kWellLoopPose = 9u;
constexpr u32 kWellLoopFrames = 3u;
constexpr usize kWellEndPose = 12u;
constexpr u32 kLatinW = 248u, kLatinH = 72u, kLatinRowH = 36u, kLatinY0 = 72u, kLatinAltClut = 7u;
constexpr u32 kCmdCount = 14u, kCmdCols = 7u, kCmdClutBase = 8u, kCmdSize = 24u;
constexpr u32 kFaceCols = 6u, kFaceW = 40u, kFaceH = 48u;

void Title(std::vector<RenderImage>& art, const CatalogSource& disc) {
    const auto demo = ReadArchive(disc, "bin/etc/demo.emi");
    const auto colors = Palette(demo, 0x80034000u);
    const auto letters = Texture(demo, 0x12080400u);
    const auto number = Texture(demo, 0x16080400u);
    const auto credits = Texture(demo, 0x1a080400u);
    const auto background = Texture(demo, 0x0a001000u);

    // The mural spans four 8-bit pages, each with a separate CLUT.
    art[std::to_underlying(UIArt::Mural)] = Decode(kTitle.mural_w, kTitle.mural_h, [&](u32 x, u32 y) {
        return Sheet{background, colors, kBpp8}.Sample(x, y, kTitle.mural_clut_base + x / kTitle.mural_page_w);
    });
    // Both wide logo layers wrap their right ends into unused space below the first strip.
    art[std::to_underlying(UIArt::Numeral)] = Decode(kTitle.num_w, kTitle.num_h, [&](u32 x, u32 y) -> u16 {
        const Sheet sheet{number, colors, kBpp8};
        if (x < kTitle.num_split_x) return sheet.Sample(x, y, 1u);
        return y < kTitle.num_cut_y ? u16{0} : sheet.Sample(x - kTitle.num_split_x, y + kTitle.num_wrap_y, 1u);
    });
    art[std::to_underlying(UIArt::Wordmark)] = Decode(kTitle.wm_w, kTitle.wm_h, [&](u32 x, u32 y) {
        const Sheet sheet{letters, colors, kBpp8};
        return x < kTitle.wm_split_x ? sheet.Sample(x, y, 0u)
                                     : sheet.Sample(x - kTitle.wm_split_x, y + kTitle.wm_h, 0u);
    });
    // Title credits/prompt strips live on the 8-bit credits page with CLUT 2 (VRAM row 486).
    const Sheet cred_sheet{credits, colors, kBpp8};
    art[std::to_underlying(UIArt::PressStart)] =
        Region(cred_sheet, kTitle.cred_clut, 0u, 0u, kTitle.prompt_w, kTitle.cred_h);
    art[std::to_underlying(UIArt::Copyright)] =
        Region(cred_sheet, kTitle.cred_clut, 0u, kTitle.cred_h, kTitle.cred_w, kTitle.cred_h);
    art[std::to_underlying(UIArt::CopyrightLine2)] = Decode(kTitle.cred2_w, kTitle.cred_h, [&](u32 x, u32 y) {
        return cred_sheet.Sample(x < kTitle.cred_w ? x : x - kTitle.cred_w,
                                 x < kTitle.cred_w ? kTitle.cred2_y1 + y : kTitle.cred2_y2 + y, kTitle.cred_clut);
    });
}

void Fishing(std::vector<RenderImage>& art, const CatalogSource& disc) {
    const auto area = ReadArchive(disc, "bin/world00/area030.emi");
    const auto album = Texture(area, 0x0a081000u);
    const auto colors = Palette(area, 0x80033e00u);
    const auto data = Entry(area, 0x801d0c00u);
    if (data.size() < kFishingDataMinSize) throw std::runtime_error("truncated fishing sprites");
    const AreaSprites actors(area);
    // Species and lures refer to area actor IDs in the USA fishing overlay.
    for (u32 i = 0; i < kFish.count; ++i) {
        art[std::to_underlying(UIArt::FishCards) + i] =
            Region({album, colors, kBpp4}, kFish.card_clut_base + i, kFish.card_x0 + i % kFish.card_cols * kFish.card_w,
                   i / kFish.card_cols * kFish.card_h, kFish.card_w, kFish.card_h);
        const auto id = core::LoadLe<u16>(data.data() + kFishRecordOffset + i * kFishRecordStride + kFishActorIdOffset);
        // Keep the airborne portion of the jump.
        for (u32 f = 0; f < kFish.frames; ++f) {
            art[std::to_underlying(UIArt::Fish) + i * kFish.frames + f] =
                actors.Render(id, 0u, false, kFish.jump_start + f);
        }
    }
    for (u32 i = 0; i < kFish.lure_count; ++i) {
        const auto id = core::LoadLe<u16>(data.data() + kLureRecordOffset + i * kLureRecordStride + kLureActorIdOffset);
        for (u32 f = 0; f < kFish.frames; ++f) {
            art[std::to_underlying(UIArt::Lures) + i * kFish.frames + f] = actors.Render(id, 0u, false, f);
        }
    }
    // Only the first six drawing frames belong to Ryu. Later cells are individual line tips.
    for (u32 f = 0; f < kFish.angler_frames; ++f)
        art[std::to_underlying(UIArt::Angler) + f] = actors.Render(kFish.angler_actor, 2u, false, f);
    art[std::to_underlying(UIArt::Angler) + kFish.angler_frames] = actors.Render(kFish.angler_actor);
}

void VillageAndShisu(std::vector<RenderImage>& art, const CatalogSource& disc) {
    const AreaSprites village(ReadArchive(disc, "bin/world04/area175.emi"));
    constexpr std::array<u16, 7> kFairies{390u, 391u, 392u, 732u, 733u, 734u, 735u};
    for (usize i = 0; i < kFairies.size(); ++i) {
        for (usize f = 0; f < kVillage.fairy_frames; ++f) {
            art[std::to_underlying(UIArt::Fairies) + i * kVillage.fairy_frames + f] =
                village.Render(kFairies[i], 1u, false, f);
        }
    }
    const AreaSprites kitchen(ReadArchive(disc, "bin/world03/area130.emi"));
    art[std::to_underlying(UIArt::Chef)] = kitchen.Render(kVillage.chef_actor);
    for (u32 i = 0; i < kVillage.shisu_poses; ++i)
        art[std::to_underlying(UIArt::Shisu) + i] = kitchen.Render(kVillage.shisu_actor, i);
}

void VillageMenu(std::vector<RenderImage>& art, const CatalogSource& disc) {
    const auto casino = ReadArchive(disc, "bin/etc/commu02.emi");
    const auto cards = Texture(casino, 0x1c080200u);
    const auto card_colors = Palette(casino, 0x80035700u);
    for (u32 i = 0; i < kVillage.card_count; ++i) {
        art[std::to_underlying(UIArt::Cards) + i] =
            Region({cards, card_colors, kBpp4}, 0u, i % kVillage.card_cols * kVillage.card_w,
                   i / kVillage.card_cols * kVillage.card_h, kVillage.card_w, kVillage.card_h);
    }

    const auto village = ReadArchive(disc, "bin/etc/commu01.emi");
    const auto buttons = Texture(village, 0x1c080200u);
    const auto button_colors = Palette(village, 0x80033c00u);
    const Sheet icons{buttons, button_colors, kBpp4};
    const auto menu = Entry(village, 0x801d0c00u);
    // Hunt, Clear and Build are six-byte UV records preceding the menu labels.
    if (menu.size() < kVillageButtonDirMinSize) throw std::runtime_error("truncated village button directory");
    const auto jobs = std::to_underlying(UIArt::Jobs);
    for (u32 i = 0; i < kVillage.job_count; ++i) {
        const auto row = menu.subspan(kVillageJobUvOffset + i * kVillageJobUvStride, kVillageJobUvStride);
        art[jobs + i] = Region(icons, 1u, std::to_integer<u32>(row[0]), std::to_integer<u32>(row[1]), kVillage.job_w,
                               kVillage.job_h);
    }
    // COMMU01 maps its label directory to a row of badges. The Inn uses a wider wordmark below it.
    for (u32 i = 0; i < kVillage.badge_count; ++i) {
        const auto badge = std::to_integer<u32>(menu[kVillageBadgeOffset + i]);
        art[jobs + kVillage.job_count + i] =
            badge == kVillage.inn_badge
                ? Region(icons, 1u, kVillage.inn_x, kVillage.inn_y, kVillage.inn_w, kVillage.badge_size)
                : Region(icons, 1u, kVillage.badge_x0 + badge * kVillage.badge_size, kVillage.badge_y,
                         kVillage.badge_size, kVillage.badge_size);
    }
}

void Desert(std::vector<RenderImage>& art, const CatalogSource& disc) {
    const auto area = ReadArchive(disc, "bin/world04/area189.emi");
    const auto sky = Texture(area, 0x0a081000u);
    const auto colors = Palette(area, 0x80033e00u);
    // The second page holds the daytime sky, the night sky and the horizon silhouettes.
    const Sheet page{sky, colors, kBpp8};
    art[std::to_underlying(UIArt::Night)] = Region(page, kNight.clut, kNight.x, kNight.y, kNight.w, kNight.h);
    art[std::to_underlying(UIArt::Dunes)] = Region(page, kDunes.clut, kDunes.x, kDunes.y, kDunes.w, kDunes.h);

    auto walk = AreaSprites(area).Animation(kTravelerActor, 1u);
    const auto start = std::to_underlying(UIArt::Traveler);
    if (walk.frames.size() != kTravelerWalkFrames) throw std::runtime_error("invalid desert walk cycle");
    for (usize i = 0; i < walk.frames.size(); ++i) art[start + i] = std::move(walk.frames[i]);
}

void Well(std::vector<RenderImage>& art, const CatalogSource& disc) {
    const AreaSprites actors(ReadArchive(disc, "bin/world01/area068.emi"));
    const auto first = std::to_underlying(UIArt::Well);
    art[first] = actors.Render(kWellActor, kWellFirstPose);
    for (u32 i = 0; i < kWellLoopFrames; ++i) art[first + 1u + i] = actors.Render(kWellActor, kWellLoopPose, false, i);
    art[first + 1u + kWellLoopFrames] = actors.Render(kWellActor, kWellEndPose);
}

std::vector<RenderImage> LoadArt(const CatalogSource& disc) {
    std::vector<RenderImage> art(std::to_underlying(UIArt::Count));
    Title(art, disc);
    const auto start = ReadArchive(disc, "bin/etc/start.emi");
    const auto options = Texture(start, 0x1c000200u);
    const auto option_colors = Palette(start, 0x80033e00u);
    const Sheet labels{options, option_colors, kBpp4};
    art[std::to_underlying(UIArt::NewGame)] =
        Region(labels, kNewGame.clut, kNewGame.x, kNewGame.y, kNewGame.w, kNewGame.h);
    art[std::to_underlying(UIArt::LoadGame)] =
        Region(labels, kLoadGame.clut, kLoadGame.x, kLoadGame.y, kLoadGame.w, kLoadGame.h);

    const auto first = ReadArchive(disc, "bin/etc/first.emi");
    const auto font = Texture(first, 0x1e000200u);
    const auto text_colors = Palette(first, 0x80033800u);
    const Sheet font_sheet{font, text_colors, kBpp4};
    art[std::to_underlying(UIArt::Cursor)] =
        Region(font_sheet, kCursor.clut, kCursor.x, kCursor.y, kCursor.w, kCursor.h);
    art[std::to_underlying(UIArt::Trademark)] =
        Region(font_sheet, kTrademark.clut, kTrademark.x, kTrademark.y, kTrademark.w, kTrademark.h);
    // Palette 7 omits the drop shadow, preserving the counters of dark glyphs on selected rows.
    art[std::to_underlying(UIArt::Latin)] = Decode(kLatinW, kLatinH, [&](u32 x, u32 y) {
        return font_sheet.Sample(x, kLatinY0 + y % kLatinRowH, y < kLatinRowH ? 0u : kLatinAltClut);
    });
    const auto commands = Texture(first, 0x080f0201u);
    const Sheet cmd_sheet{commands, text_colors, kBpp4};
    for (u32 i = 0; i < kCmdCount; ++i) {
        art[std::to_underlying(UIArt::Commands) + i] =
            Region(cmd_sheet, kCmdClutBase + i / kCmdCols, i % kCmdCols * kCmdSize, 0u, kCmdSize, kCmdSize);
    }

    const auto frame_colors = Palette(first, 0x80033a00u);
    const auto faces = Texture(first, 0x1c080200u);
    const auto face_colors = Palette(first, 0x80033c00u);
    DecodeMenuChrome(art, start, font, text_colors, frame_colors, face_colors);
    // Stored in actor_index order: Ryu, Nina, Rei, Teepo, Momo, Peco, Garr.
    struct Face {
        u32 slot;
        u32 clut;
    };
    constexpr std::array<Face, 7> kParty{{{3u, 11u}, {9u, 15u}, {5u, 13u}, {4u, 12u}, {1u, 1u}, {8u, 14u}, {2u, 10u}}};
    usize face = std::to_underlying(UIArt::Portraits);
    for (const auto& [slot, clut] : kParty) {
        art[face++] = Region({faces, face_colors, kBpp4}, clut, slot % kFaceCols * kFaceW, slot / kFaceCols * kFaceH,
                             kFaceW, kFaceH);
    }
    Fishing(art, disc);
    VillageAndShisu(art, disc);
    VillageMenu(art, disc);
    Desert(art, disc);
    Well(art, disc);
    return art;
}

} // namespace

namespace bof3::assets::import {
std::vector<sim::RenderImage> LoadArtCatalog(const CatalogSource& disc) {
    return LoadArt(disc);
}
} // namespace bof3::assets::import

extern "C" bool engine_load_art(const char* source, std::vector<sim::RenderImage>* out, core::Str* error) {
    return bof3::assets::import::LoadCatalog(source, out, error, LoadArt);
}
