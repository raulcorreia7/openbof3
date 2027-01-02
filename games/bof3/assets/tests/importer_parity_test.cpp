#include <bof3/assets/formats/abilities.hpp>
#include <bof3/assets/formats/addresses.hpp>
#include <bof3/assets/formats/area.hpp>
#include <bof3/assets/formats/emi.hpp>
#include <bof3/assets/formats/messages.hpp>
#include <bof3/assets/formats/packed_sprite.hpp>
#include <bof3/assets/formats/registry.hpp>
#include <bof3/assets/formats/sprite.hpp>
#include <bof3/assets/formats/str.hpp>
#include <bof3/assets/import/area_sprites.hpp>
#include <bof3/assets/import/bof3_asset_extractor.hpp>
#include <bof3/assets/import/catalog.hpp>
#include <bof3/assets/import/importer_abi.h>
#include <bof3/assets/import/retail_adapter.hpp>
#include <bof3/assets/import/retail_tables.hpp>
#include <bof3/assets/import/streams.hpp>
#include <bof3/assets/import/ui_assets_internal.hpp>
#include <bof3/assets/schema/content.hpp>
#include <bof3/assets/schema/cooked_content.hpp>
#include <bof3/assets/schema/ui_art.hpp>
#include <bof3/systems/battle/boss_rules.hpp>
#include <content/localization/text.hpp>
#ifdef BOF3_TEST_AUDIO_CLIENT
  #include <engine/client/audio/audio.hpp>
#endif
#include <engine/core/bytes.hpp>
#include <engine/core/hash.hpp>
#include <engine/core/json/json.hpp>
#include <engine/core/sha256.hpp>
#include <engine/core/utf8.hpp>
#include <engine/platform/fs/files.hpp>
#include <engine/sim/host_bridge.hpp>

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstring>
#include <doctest/doctest.h>
#include <filesystem>
#include <fixtures/test_helpers.hpp>
#include <map>
#include <memory>
#include <span>
#include <sstream>
#include <utility>
#include <vector>

namespace {

using namespace bof3::assets::import;
using bof3::FieldMap;
using bof3::UIArt;
using Counts = std::map<StrView, usize>;

Counts AuditFile(const DiscCueReader& disc, const DiscFileEntry& file) {
    using namespace bof3::assets::formats;
    if (file.path.ends_with(".str")) {
        REQUIRE(file.size % 2048 == 0);
        Counts counts;
        std::vector<byte> movie;
        Sectors(disc, file, [&](ByteSpan payload) {
            const auto xa = ParseXa(payload);
            REQUIRE(std::ranges::equal(EncodeXa(xa), payload));
            const char* key = "other-sector";
            if ((xa.submode & 4u) != 0u) {
                key = "audio-sector";
            } else if ((xa.submode & 2u) != 0u) {
                key = "video-sector";
            }
            ++counts[key];
            if (file.path.starts_with("logo/")) movie.insert(movie.end(), payload.begin(), payload.end());
        });
        if (!movie.empty()) {
            const auto dec = ParseStr(movie);
            REQUIRE(EncodeStr(dec) == movie);
            counts["movie-frame"] = dec.Frames().size();
        }
        return counts;
    }
    auto bytes = disc.ReadFile(file.path);
    REQUIRE(bytes.has_value());
    REQUIRE(bytes->size() == file.size);
    if (file.path.ends_with(".emi")) {
        auto arch = ParseEmi(*bytes);
        Counts c;
        for (auto& e : arch.entries) {
            const Input in{e.payload, e.file_type, e.ram_ptr};
            const auto* codec = ClassifyEntry(in);
            REQUIRE(codec != nullptr);
            e.payload = codec->encode(codec->decode(in));
            ++c[codec->id];
        }
        REQUIRE(EncodeEmi(arch) == *bytes);
        return c;
    }
    const StrView view{reinterpret_cast<const char*>(bytes->data()), bytes->size()};
    if (file.path == "system.cnf") {
        REQUIRE(view.starts_with("BOOT = cdrom:"));
        return {{"boot-config", 1}};
    }
    REQUIRE(view.starts_with("PS-X EXE"));
    return {{"executable-header", 1}};
}

StrView ClassifyFamily(StrView path) {
    constexpr std::array<std::pair<StrView, StrView>, 13> kPre{{
        {"bin/world", "areas"},
        {"bin/benemy/", "benemy"},
        {"bin/bgm/", "bgm"},
        {"bin/bmagic/", "bmagic"},
        {"bin/boss/", "boss"},
        {"bin/bplchar/", "bplchar"},
        {"bin/plchar/", "plchar"},
        {"bin/scenario/", "scenario"},
        {"bin/etc/", "etc"},
        {"bin/battle/", "battle"},
        {"bin/bmag_xa/", "boot_and_xa"},
        {"bin/sce_xa/", "boot_and_xa"},
        {"logo/", "boot_and_xa"},
    }};
    for (const auto& [p, f] : kPre)
        if (path.starts_with(p)) return f;
    return (path == "system.cnf" || path == "slus_004.22") ? "boot_and_xa" : "unknown";
}

bool TileHasPixel(const FieldMap& area, u32 slot, u32 cols, bool opaque_black) {
    const u32 sx = (slot % cols) * 16u;
    const u32 sy = (slot / cols) * 16u;
    for (u32 py = 0; py < 16u; ++py)
        for (u32 px = 0; px < 16u; ++px) {
            const usize o = ((sy + py) * area.atlas_width + (sx + px)) * 4u;
            const bool black = area.atlas[o] == byte{} && area.atlas[o + 1] == byte{} && area.atlas[o + 2] == byte{};
            if (opaque_black ? (area.atlas[o + 3] == byte{255} && black) : (area.atlas[o + 3] > byte{} && !black))
                return true;
        }
    return false;
}

// The menu importer floors channel values. The native VRAM renderer repeats the top bits.
bool SameVramChannel(byte actual, byte channel) {
    const auto five = std::to_integer<u32>(channel) >> 3u;
    return std::to_integer<u32>(actual) == ((five << 3u) | (five >> 2u));
}

void CheckVramRegion(const DecodedUiAsset& atlas, const sim::RenderImage& image, usize x, usize y) {
    REQUIRE((x + image.width <= atlas.width && y + image.height <= atlas.height));
    const usize stride = image.width * 4u;
    for (usize row = 0u; row < image.height; ++row) {
        const auto pixels = std::span{atlas.rgba}.subspan(((y + row) * atlas.width + x) * 4u, stride);
        CHECK(std::ranges::equal(pixels, std::span{image.rgba}.subspan(row * stride, stride), SameVramChannel));
    }
}

void CheckUiChrome(const DiscCueReader& disc, const std::vector<sim::RenderImage>& art) {
    const auto chrome = DecodeUiChromeAssets(CatalogSource{disc});
    REQUIRE(chrome.has_value());
    const auto find = [&](StrView path) -> const DecodedUiAsset& {
        const auto it = std::ranges::find(*chrome, path, &DecodedUiAsset::virtual_path);
        REQUIRE(it != chrome->end());
        return *it;
    };
    CHECK(find("ui/chrome/panel_styles.png").rgba == art[std::to_underlying(UIArt::Window)].rgba);
    CHECK(find("ui/chrome/style_colors.png").rgba == art[std::to_underlying(UIArt::StyleColors)].rgba);

    const auto& panel = find("ui/chrome/dialogue_panel.png");
    REQUIRE((panel.width == 16u && panel.height == 16u && panel.rgba.size() == 16u * 16u * 4u));
    for (usize i = 3u; i < panel.rgba.size(); i += 4u) CHECK(panel.rgba[i] == byte{255});

    const auto& system = find("ui/chrome/system_menu.png");
    REQUIRE((system.width == 256u && system.height == 224u && system.rgba.size() == 256u * 224u * 4u));
    CheckVramRegion(system, art[std::to_underlying(UIArt::NewGame)], 0u, 0u);
    CheckVramRegion(system, art[std::to_underlying(UIArt::LoadGame)], 0u, 16u);
    CheckVramRegion(system, art[std::to_underlying(UIArt::Cursor)], 204u, 212u);

    const auto& cursor = find("ui/chrome/cursor_hand.png");
    CHECK((cursor.width == 24u && cursor.height == 12u));
    CHECK(std::ranges::equal(cursor.rgba, art[std::to_underlying(UIArt::Cursor)].rgba, SameVramChannel));

    CHECK(std::ranges::equal(find("ui/chrome/menu_backdrop.png").rgba,
                             art[std::to_underlying(UIArt::MenuBackdrop)].rgba, SameVramChannel));
    constexpr std::array<StrView, 7> kPartyNames{"ryu", "nina", "rei", "teepo", "momo", "peco", "garr"};
    for (usize i = 0; i < kPartyNames.size(); ++i) {
        const auto& portrait = find("ui/chrome/portrait_" + Str{kPartyNames[i]} + ".png");
        CHECK(std::ranges::equal(portrait.rgba, art[std::to_underlying(UIArt::Portraits) + i].rgba, SameVramChannel));
    }

    const auto& commands = find("ui/chrome/battle_commands.png");
    REQUIRE((commands.width == 192u && commands.height == 80u && commands.rgba.size() == 192u * 80u * 4u));
    for (usize i = 0; i < 14u; ++i) {
        const auto& icon = art[std::to_underlying(UIArt::Commands) + i];
        REQUIRE((icon.width == 24u && icon.height == 24u));
        CheckVramRegion(commands, icon, i % 7u * 24u, i / 7u * 24u);
    }

    const auto& icons = find("ui/chrome/icons_8x8.png");
    for (usize i = 0; i < 16u; ++i) CheckVramRegion(icons, art[std::to_underlying(UIArt::Icons8) + i], i * 8u, 0u);

    const auto first = CatalogSource{disc}.Archive("bin/etc/first.emi");
    const auto page = ui_assets::Texture(first, ui_assets::kFontUpload);
    const auto palette = ui_assets::Palette(first, ui_assets::kTextPalette);
    const ui_assets::Sheet font{page, palette, ui_assets::kBpp4};
    const auto& marker = find("ui/chrome/wait_marker.png");
    REQUIRE((marker.width == 8u && marker.height == 8u));
    CheckVramRegion(marker, ui_assets::Region(font, 12u, 208u, 248u, 8u, 8u), 0u, 0u);

    const auto& status = find("ui/chrome/battle_status.png");
    REQUIRE((status.width == 256u && status.height == 712u));
    CheckVramRegion(status, ui_assets::Region(font, 11u, 128u, 216u, 8u, 8u), 0u, 704u);
    CheckVramRegion(status, ui_assets::Region(font, 14u, 144u, 216u, 8u, 8u), 8u, 704u);
    CheckVramRegion(status, ui_assets::Region(font, 11u, 152u, 216u, 8u, 8u), 16u, 704u);

    const auto& cells = find("ui/chrome/camp_cells.png");
    REQUIRE((cells.width == 144u && cells.height == 32u && cells.rgba.size() == 144u * 32u * 4u));
    CheckVramRegion(cells, ui_assets::Region(font, 0u, 120u, 0u, 96u, 8u), 16u, 8u);
    CheckVramRegion(cells, ui_assets::Region(font, 12u, 216u, 248u, 16u, 8u), 40u, 0u);
    CheckVramRegion(cells, ui_assets::Region(font, 0u, 80u, 0u, 136u, 8u), 0u, 16u);
    CheckVramRegion(cells, ui_assets::Region(font, 7u, 80u, 0u, 136u, 8u), 0u, 24u);
    CheckVramRegion(cells, ui_assets::Region(font, 7u, 208u, 8u, 8u, 8u), 136u, 24u);

    const auto& atlas = find("ui/chrome/latin.png");
    REQUIRE((atlas.width == 256u && atlas.height == 128u && atlas.rgba.size() == 256u * 128u * 4u));
    CheckVramRegion(atlas, ui_assets::Region(font, 0u, 0u, 64u, 256u, 64u), 0u, 64u);
    CheckVramRegion(atlas, ui_assets::Region(font, 7u, 0u, 64u, 256u, 64u), 0u, 0u);
    // The catalog's packed menu font stays independent of the UI texture layout.
    const auto& menu = art[std::to_underlying(UIArt::Latin)];
    REQUIRE((menu.width == 248u && menu.height == 72u));
}

void CheckUiArt(const std::vector<sim::RenderImage>& art) {
    REQUIRE(art.size() == std::to_underlying(UIArt::Count));
    for (const auto& img : art) {
        CHECK((img.rgba.size() == usize{img.width} * img.height * 4 &&
               std::ranges::any_of(img.rgba, [](byte v) { return v != byte{}; })));
    }
    CHECK((art[std::to_underlying(UIArt::Night)].width == 256 && art[std::to_underlying(UIArt::Night)].height == 88));
    const auto first = std::to_underlying(UIArt::Traveler);
    CHECK(art[first].rgba != art[first + 1].rgba);
    for (const auto& [id, w, h] : std::array<std::tuple<UIArt, u32, u32>, 7>{{{UIArt::PressStart, 224u, 16u},
                                                                              {UIArt::Trademark, 12u, 10u},
                                                                              {UIArt::Copyright, 160u, 16u},
                                                                              {UIArt::CopyrightLine2, 304u, 16u},
                                                                              {UIArt::Cursor, 24u, 12u},
                                                                              {UIArt::NewGame, 128u, 16u},
                                                                              {UIArt::LoadGame, 144u, 16u}}}) {
        CHECK((art[std::to_underlying(id)].width == w && art[std::to_underlying(id)].height == h));
    }
    const auto& cur = art[std::to_underlying(UIArt::Cursor)];
    u32 mag = 0;
    for (usize o = 0; o + 3u < cur.rgba.size(); o += 4u)
        if (std::to_integer<u32>(cur.rgba[o]) > 180u && std::to_integer<u32>(cur.rgba[o + 1u]) < 60u &&
            std::to_integer<u32>(cur.rgba[o + 2u]) > 100u)
            ++mag;
    CHECK(mag == 0u);
    for (u32 i = 0; i < 4u; ++i) {
        CHECK((art[std::to_underlying(UIArt::FrameCorners) + i].width == 16u &&
               art[std::to_underlying(UIArt::FrameEdges) + i].width == 8u &&
               art[std::to_underlying(UIArt::MenuBackdrop) + i].width == 64u &&
               art[std::to_underlying(UIArt::MenuBackdrop) + i].height == 240u));
    }
    for (u32 i = 0; i < 16u; ++i)
        CHECK((art[std::to_underlying(UIArt::Icons8) + i].width == 8u &&
               art[std::to_underlying(UIArt::Icons8) + i].height == 8u));

    const auto& st = art[std::to_underlying(UIArt::StyleColors)];
    REQUIRE((st.width == 5u && st.height == 1u));
    for (u32 s = 0; s < 5u; ++s) {
        const usize o = usize{s} * 4u;
        CHECK((std::to_integer<u32>(st.rgba[o + 3u]) == 255u &&
               std::max({std::to_integer<u32>(st.rgba[o]), std::to_integer<u32>(st.rgba[o + 1u]),
                         std::to_integer<u32>(st.rgba[o + 2u])}) >= 32u));
    }
    CHECK((std::to_integer<u32>(st.rgba[6u]) > std::to_integer<u32>(st.rgba[4u]) &&
           std::to_integer<u32>(st.rgba[9u]) > std::to_integer<u32>(st.rgba[8u])));

    const auto& win = art[std::to_underlying(UIArt::Window)];
    REQUIRE((win.width == 80u && win.height == 16u));
    std::array<u32, 5> ar{};
    std::array<u32, 5> ag{};
    std::array<u32, 5> ab{};
    for (u32 s = 0; s < 5u; ++s) {
        u32 wm = 0;
        for (u32 y = 0; y < 16u; ++y)
            for (u32 x = 0; x < 16u; ++x) {
                const usize o = (usize{y} * win.width + s * 16u + x) * 4u;
                const u32 r = std::to_integer<u32>(win.rgba[o]);
                const u32 g = std::to_integer<u32>(win.rgba[o + 1u]);
                const u32 b = std::to_integer<u32>(win.rgba[o + 2u]);
                ar[s] += r;
                ag[s] += g;
                ab[s] += b;
                if (r > 180u && g < 80u && b > 160u) ++wm;
            }
        ar[s] /= 256u;
        ag[s] /= 256u;
        ab[s] /= 256u;
        CHECK((wm == 0u && std::max({ar[s], ag[s], ab[s]}) >= 30u));
    }
    CHECK((ag[2] > ar[2] && ag[2] > ab[2] && ar[3] > ab[3]));
}

// Compare at the unchanged actor origin, including every opaque pixel under
// the wing joints. An enlarged but empty canvas must also fail.
bool PreservesPose(const sim::RenderImage& original, const sim::RenderImage& extended, usize dx, usize dy) {
    if (original.width + dx > extended.width || original.height + dy > extended.height) return false;
    for (usize y = 0; y < original.height; ++y) {
        for (usize x = 0; x < original.width; ++x) {
            const auto before = original.view.subspan((y * original.width + x) * 4u, 4u);
            if (before.back() == byte{}) continue;
            const auto after = extended.view.subspan(((y + dy) * extended.width + x + dx) * 4u, 4u);
            if (!std::ranges::equal(before, after)) return false;
        }
    }
    return true;
}

void CheckGuardianWings(const DiscCueReader& disc, StrView path) {
    CAPTURE(path);
    const AreaSprites actors(ReadArchive(disc, path));
    // The open spar reaches 14 texels left. The far spine ends 25 above
    // its hinge, and the lunging claw extends 19 above the front joint.
    struct Pose {
        u16 slot;
        usize frames;
        i32 left, top;
        u32 width, height;
    };
    constexpr Pose kPoses[] = {{0u, 8u, 116, 119, 223u, 176u}, {2u, 17u, 132, 136, 253u, 185u}};
    for (const auto& pose : kPoses) {
        CAPTURE(pose.slot);
        const auto* retail = actors.FieldClip(path, 464u, pose.slot);
        REQUIRE(retail);
        // A second lookup may evict the borrowed pose. Retain its pixel owner.
        const auto original = *retail;
        const auto* clip = actors.BattleSprite(path, 464u, pose.slot);
        REQUIRE(clip);
        REQUIRE((clip->origin_x == pose.left && clip->origin_y == pose.top));
        REQUIRE((original.animation.frames.size() == pose.frames && clip->animation.frames.size() == pose.frames));
        REQUIRE((pose.left > original.origin_x && pose.top > original.origin_y));
        const auto dx = static_cast<usize>(pose.left - original.origin_x);
        const auto dy = static_cast<usize>(pose.top - original.origin_y);
        for (usize i = 0; i < pose.frames; ++i) {
            CAPTURE(i);
            const auto& frame = clip->animation.frames[i];
            REQUIRE((frame.width == pose.width && frame.height == pose.height));
            CHECK(PreservesPose(original.animation.frames[i], frame, dx, dy));
            // Each independently moving tip must reach above the entire retail canvas.
            const auto tips = frame.view.first(dy * frame.width * 4u);
            const auto pivot = static_cast<usize>(pose.left);
            bool near_tip = false;
            bool far_tip = false;
            for (usize pixel = 0; pixel < tips.size() / 4u; ++pixel) {
                if (tips[4u * pixel + 3u] == byte{}) continue;
                if (pixel % frame.width < pivot)
                    near_tip = true;
                else
                    far_tip = true;
            }
            CHECK((near_tip && far_tip));
        }
    }
}

void CheckAreasCorpus(const char* source) {
    std::vector<FieldMap> areas;
    Str error;
    REQUIRE_MESSAGE(engine_load_areas(source, &areas, &error), error.c_str());
    REQUIRE(areas.size() == 200u);

    usize tiles = 0;
    usize cells = 0;
    usize trav = 0;
    usize ground = 0;
    usize ord = 0;
    usize units = 0;
    usize forms = 0;
    usize scripted = 0;
    usize faces = 0;
    usize anim_maps = 0;
    usize timelines = 0;
    usize keyframes = 0;
    usize patched = 0;
    usize rated = 0;
    for (const auto& a : areas) {
        const usize cnt = usize{a.width} * a.height;
        REQUIRE((cnt > 0u && a.tiles.size() == cnt && a.grid.size() == cnt && a.cell_flags.size() == cnt &&
                 a.corner_heights.size() == cnt && a.colors.size() == cnt &&
                 a.atlas.size() == usize{a.atlas_width} * a.atlas_height * 4));
        const usize slots = a.atlas.size() / 1024u;
        CHECK(usize{std::ranges::max(a.grid)} < slots);
        if (!a.animations.empty()) ++anim_maps;
        timelines += a.animations.size();
        for (const auto& t : a.animations) {
            keyframes += t.frames.size();
            CHECK((!t.frames.empty() && t.slot < slots && t.frames.back().first + 1 == t.period &&
                   std::ranges::is_sorted(t.frames)));
        }
        faces += a.geometry.size();
        tiles += cnt;
        cells += a.decoded_cell_count;
        units += a.units.size();
        forms += a.formations.size();
        scripted += a.scripted_formations.size();
        const auto open = std::ranges::count(a.tiles, 0);
        if (open > 0) ++trav;
        ord += static_cast<usize>(std::ranges::count_if(a.cell_flags, bof3::IsCellOrdinary));
        ground += static_cast<usize>(open);
        CHECK(a.formation_weights.size() == a.formations.size());
        if (!a.cell_patches.empty()) ++patched;
        for (const auto& z : a.music_zones)
            if (z.encounter_rate > 0u) ++rated;
    }
    CHECK((tiles == 1263531u && faces == 99535u && anim_maps == 117u && timelines == 12754u && keyframes == 85921u &&
           patched > 0u && rated > 0u && cells == 26219u && forms == 544u && scripted == 55u && ord == 275084u &&
           ground == 282435u && trav == 191u && units == 448u));

    // Area-specific geometry, animation, terrain, and placements spot checks.
    const auto& a75 = areas[75];
    CHECK(a75.animations.size() >= 100u);
    usize bq = 0;
    for (const auto& f : a75.geometry)
        if (f.vertices[0].z >= 47.0f && f.vertices[0].z <= 55.0f && f.vertices[0].x <= 22.0f) {
            CHECK_FALSE(TileHasPixel(a75, f.texture, a75.atlas_width / 16u, true));
            ++bq;
        }
    CHECK(bq >= 30u);
    const auto& a24 = areas[24];
    const auto& a67 = areas[67];
    CHECK((a24.models.size() >= 3u && a24.models[0].quads.size() == 27u && !a24.model_textures.empty() &&
           a24.tile_blend.size() > 1000u && !a24.animations.empty() && a67.models.size() >= 4u &&
           !a67.model_textures.empty()));
    CHECK(std::ranges::all_of(a24.animations, [&](const auto& t) {
        return TileHasPixel(a24, t.frames[0].second, a24.atlas_width / 16u, false);
    }));

    const auto& glaus = areas[23];
    const auto& manor = areas[15];
    const auto& haz = areas[103];
    const auto& first = areas[0];
    CHECK((std::ranges::count_if(glaus.cell_flags, [](auto f) { return bof3::HasFlag(f, bof3::CellFlags::Ladder); }) ==
               8 &&
           bof3::IsLadderFacingAllowed(glaus.cell_flags[65u * glaus.width + 27u], 3u) &&
           bof3::IsLadderClimbUpAllowed(glaus.cell_flags[65u * glaus.width + 27u], 7u)));
    CHECK((std::ranges::count_if(manor.cell_flags, [](auto f) { return bof3::HasFlag(f, bof3::CellFlags::Ledge); }) ==
               12 &&
           bof3::SampleTerrainStep(manor.width, manor.height, manor.corner_heights, {29.0f, 16.5f}, 5u).TooHigh()));
    CHECK((std::ranges::count_if(haz.cell_flags, [](auto f) { return bof3::HasFlag(f, bof3::CellFlags::Hazard); }) ==
               847 &&
           std::ranges::count(haz.tiles, 0) == 2133));
    CHECK((first.area_id == "area000" && areas.back().area_id == "area199" && first.width == 100u &&
           first.height == 80u && first.grid[336] == 223));

    using bof3::Placement;
    using bof3::PlacementKind;
    auto count_p = [&](PlacementKind k) {
        usize n = 0;
        for (const auto& a : areas) n += static_cast<usize>(std::ranges::count(a.placements, k, &Placement::kind));
        return n;
    };
    CHECK((count_p(PlacementKind::Warp) == 1551u && count_p(PlacementKind::Entrance) == 156u &&
           count_p(PlacementKind::Chest) == 302u));
    CHECK((areas[3].units[3].name == "Eye Goo" &&
           areas[2].scripted_formations == std::vector<std::vector<u32>>{{0, 1}} &&
           areas[120].units[1].name == "Torch"));

    bof3::FieldStory route;
    auto doorway = [&] {
        for (const auto& w : areas[3].placements)
            if (w.kind == PlacementKind::Warp && w.position == Vec2(1.5f, 49.0f) && w.Active(route, areas[3]))
                return w.value;
        return 0u;
    };
    CHECK(doorway() == 5u);
    route.conditions.push_back(bof3::FieldStory::LocalFlag(2, 28));
    CHECK(doorway() == 11u);
    route.conditions.push_back(bof3::FieldStory::LocalFlag(2, 32));
    CHECK(doorway() == 12u);

    // Enemies, sprites, system messages, and battle animations.
    std::vector<sim::RenderImage> monsters;
    std::vector<sim::RenderImage> sprites;
    REQUIRE_MESSAGE(engine_load_enemies(source, &monsters, &error), error.c_str());
    CHECK((std::ranges::count_if(monsters, [](const auto& i) { return !i.rgba.empty(); }) == 175 &&
           monsters[181].width == 302 && monsters[181].height == 319 && monsters[425].width == 228));
    REQUIRE_MESSAGE(engine_load_sprites(source, &sprites, &error), error.c_str());
    CHECK((sprites.size() >= 64u && sprites[0].width == 24 && sprites[0].height == 40 &&
           sprites[47].rgba != sprites[0].rgba));

    DiscCueReader disc;
    REQUIRE(disc.Open(source).has_value());
    bof3::GameContent content;
    content.areas = std::move(areas);
    LoadSystemMessages(disc, content);
    LoadBattleParty(disc, content);
    LoadEnemyArt(disc, content);
    const auto has_idle = [](const auto& a) { return a.idle.Sample(0) != nullptr; };
    const auto has_atk = [](const auto& a) { return a.attack.Sample(0) != nullptr; };
    CHECK((content.system_messages.size() == 309 && content.system_messages[0x02] == "You found:\n{item}" &&
           content.system_messages[0xfa] == "You found the\n{gene} gene!"));
    CHECK((std::ranges::count_if(content.enemy_animations, has_idle) == 177 &&
           std::ranges::count_if(content.enemy_animations, has_atk) == 106 &&
           std::ranges::count_if(content.party_animations, has_idle) == 31 &&
           std::ranges::count_if(content.party_animations, has_atk) == 31));
    CHECK((AreaSprites(ReadArchive(disc, "bin/world00/area011.emi")).Animation(68, 10).Duration() == 24 &&
           AreaSprites(ReadArchive(disc, "bin/world01/area041.emi")).Animation(321, 10).Duration() == 19));
    for (const auto& a : content.areas)
        for (const auto& u : a.units) CHECK(has_idle(content.enemy_animations[u.sprite_id]));
}

void CheckMediaOverlaysAndFirstWords(const char* source, DiscCueReader& disc) {
    Str error;
    u32 limit = 0;
    u32 skip = 0;
    u32 movie_id = 0;
    engine_opening_policy(&limit, &skip);
    CHECK((limit == 220 && skip == sim::HostInputMenu && OpeningMovie(disc) == "logo/capcom30.str"));
    std::vector<Str> names;
    const std::unique_ptr<void, decltype(&engine_close_media)> catalog(
        engine_open_media(source, &names, &error, &movie_id), engine_close_media);
    REQUIRE_MESSAGE(catalog, error);
    CHECK((names.size() == 7032 && movie_id != 0u));

    const auto exe = disc.ReadFile("slus_004.22");
    REQUIRE(exe.has_value());
    bof3::GameContent content;
    LoadScores(disc, content);
    CHECK((content.scores.size() == 165 && content.battle_packages.size() == 56));
    for (const auto& s : content.scores) CHECK(std::ranges::contains(names, s));
    usize zones = 0;
    for (usize i = 0; i < 200; ++i) {
        FieldMap area;
        DecodeMusicZones(*exe, i, area);
        zones += area.music_zones.size();
        if (i == 2) CHECK(content.scores[area.Zone({12.5f, 6.5f})->music - 1] == "Music  bgm004 / 1");
    }
    CHECK(zones == 666);

    core::AudioClip clip;
    std::vector<sim::RenderImage> frames;
    f32 fps = 0;
    bool loop = false;
    const auto has_signal = [](f32 v) { return std::abs(v) > 0.01f; };
    auto play = [&](u32 id) {
        REQUIRE_MESSAGE(engine_select_media(catalog.get(), id, &clip, &frames, &fps, &loop, &error), error);
        CHECK(std::ranges::any_of(clip.pcm_interleaved, has_signal));
#ifdef BOF3_TEST_AUDIO_CLIENT
        client::SoundWorld audio;
        REQUIRE(audio.PlayClip(&clip, Vec3{0}, 1.0f, loop));
        std::vector<f32> mixed(4096 * 2);
        for (usize i = 0; i < clip.pcm_interleaved.size() && !audio.AudibleFrames(); i += mixed.size())
            audio.RenderAudioFrames(mixed.data(), 4096, 2);
        CHECK(audio.AudibleFrames() > 0);
#endif
    };
    for (const StrView n : {"Music  bgm002 / 0", "Music  battle / 0", "Music  boss002 / 0", "XA  voice / 3",
                            "XA  s_xa00 / 2", "Sample  area000 / 2 / 10"}) {
        const auto it = std::ranges::find(names, n);
        REQUIRE(it != names.end());
        play(static_cast<u32>(it - names.begin()) + 1);
        CHECK((loop == n.starts_with("Music") && frames.empty()));
    }
    play(movie_id);
    REQUIRE((frames.size() == 231 && fps == 30.0f && clip.pcm_interleaved.size() == 732160));
    auto digest = core::kFnv1a64OffsetBasis;
    for (const auto& f : frames) digest = core::Fnv1a64Update(digest, std::span{f.rgba});
    CHECK(digest == 0x0bcaa131f6d031baULL);
    CHECK_FALSE(engine_select_media(catalog.get(), 0, &clip, &frames, &fps, &loop, &error));
    CHECK_FALSE(
        engine_select_media(catalog.get(), static_cast<u32>(names.size() + 50u), &clip, &frames, &fps, &loop, &error));

    // Boss overlay scripts, extended battle party sprites, audio clips, and parallel EMI first_word audit.
    constexpr std::array<std::tuple<StrView, usize, bof3::u32, u8>, 6> kBossChecks{{{"boss014", 16, 15, 0},
                                                                                    {"boss022", 13, 27, 0},
                                                                                    {"boss023", 16, 28, 4},
                                                                                    {"boss031", 13, 37, 0},
                                                                                    {"boss042", 16, 49, 0},
                                                                                    {"boss049", 16, 52, 0}}};
    for (const auto& [arch, idx, ai, v2] : kBossChecks) {
        const auto spec = bof3::BossRules::EnemySpec(ai, v2);
        const auto archive = ReadArchive(disc, "bin/boss/" + Str(arch) + ".emi");
        const auto& pl = archive.entries.at(idx).payload;
        CHECK_FALSE(std::ranges::search(pl, std::as_bytes(spec.scripts)).empty());
        std::vector<byte> sb;
        for (const u16 sid : spec.sound_ids) core::AppendLe<u16>(sb, sid);
        CHECK_FALSE(std::ranges::search(pl, sb).empty());
    }
    LoadBattleParty(disc, content);
    for (usize slot = 50u; slot < 64u; ++slot)
        CHECK((content.sprites[slot].rgba.size() ==
                   usize{content.sprites[slot].width} * content.sprites[slot].height * 4u &&
               content.party_animations[slot].idle.Sample(0) != nullptr));

    std::vector<core::AudioClip> clips;
    REQUIRE_MESSAGE(engine_load_audio(source, &clips, &error), error);
    REQUIRE(clips.size() == 19);
    for (usize i = 0; i < clips.size(); ++i) {
        CHECK((clips[i].sample_rate == 48000 && clips[i].channels == 2));
        if (i == 9)
            CHECK(std::ranges::all_of(clips[i].pcm_interleaved, [](f32 v) { return v == 0; }));
        else
            CHECK(std::ranges::any_of(clips[i].pcm_interleaved, has_signal));
    }

    std::vector<DiscFileEntry> archives;
    for (const auto& f : disc.ListFiles(""))
        if (f.path.ends_with(".emi")) archives.push_back(f);
    core::JobSystem jobs(4);
    std::atomic<usize> verified{0};
    std::atomic<usize> failed{0};
    jobs.ParallelFor(static_cast<u32>(archives.size()), 4u, [&](u32 s, u32 e, u32) {
        for (u32 idx = s; idx < e; ++idx) {
            const auto raw = disc.ReadFile(archives[idx].path);
            if (!raw) {
                failed.fetch_add(1u, std::memory_order_relaxed);
                continue;
            }
            try {
                const auto emi = bof3::assets::formats::ParseEmi(*raw);
                for (const auto& entry : emi.entries) {
                    if (entry.payload.size() < sizeof(u32)) continue;
                    if (core::ReadLe<u32>(std::span{entry.payload}, 0) != entry.first_word) {
                        failed.fetch_add(1u, std::memory_order_relaxed);
                        break;
                    }
                    verified.fetch_add(1u, std::memory_order_relaxed);
                }
            } catch (...) {
                failed.fetch_add(1u, std::memory_order_relaxed);
            }
        }
    });
    CHECK((archives.size() == 880 && failed.load() == 0 && verified.load() == 6344));
}

} // namespace

TEST_CASE("cooked zip verification checks each digest and decodes declared chunks") {
    const fixtures::TemporaryDirectory temp;
    const auto zip = temp.Path() / "pack.zip";
    const auto path = core::PathToUtf8(zip);
    const Str catalog{bof3::kCookedCatalogPath};
    std::map<Str, std::vector<byte>> files{
        {"pack.toml",
         fixtures::ToBytes("[pack]\nid='bof3.cooked'\nversion='1.0.0'\nrequires_sdk='1.0.0'\ntype='base'\n")},
        {Str{bof3::kCookedHeaderPath}, bof3::EncodeCookedHeader({.area_count = 1u})},
        {catalog, bof3::EncodeCookedCatalog({})},
        {Str{bof3::kCookedSpritesPath}, bof3::EncodeRenderImageTable({}, false)},
        {Str{bof3::kCookedArtPath}, bof3::EncodeRenderImageTable({}, false)},
        {Str{bof3::kCookedEnemiesPath}, bof3::EncodeRenderImageTable({}, true)},
        {Str{bof3::kCookedPartyAnimPath}, std::vector<byte>(2u * sizeof(u32))},
        {bof3::CookedAreaPath(0u), bof3::EncodeFieldMap({})},
    };
    const auto manifest = [&] {
        core::SHA256Hasher digest;
        core::json::Writer json;
        json.BeginObject().Key("format_version").value(1u).Key("entries").BeginArray();
        for (const auto& [name, data] : files) {
            const auto sha = core::Sha256Hex(data);
            digest.Update(name);
            digest.Update(":");
            digest.Update(sha);
            digest.Update("\n");
            json.BeginObject().Key("path").value(name).Key("sha256").value(sha).EndObject();
        }
        json.EndArray().Key("pack_sha256").value(digest.FinalizeHex()).EndObject();
        return fixtures::ToBytes(json.Take());
    };
    const auto verify = [&](core::ByteSpan index) {
        std::vector<fixtures::StoredZipEntry> entries{{"cook_manifest.json", index}};
        for (const auto& [name, data] : files) entries.push_back({name, data});
        fixtures::WriteStoredZip(zip, entries);
        char error[256]{};
        const bool ok = bof3_importer_verify_zip(path.c_str(), error, sizeof(error));
        CHECK(ok == (error[0] == '\0'));
        return Str{error};
    };

    const auto index = manifest();
    REQUIRE(verify(index).empty());
    files.at(catalog).clear();
    CHECK(verify(index).contains("SHA-256 mismatch"));
    CHECK(verify(manifest()).contains("corrupt cooked catalog"));
    files.at(catalog) = bof3::EncodeCookedCatalog({});
    files.erase(bof3::CookedAreaPath(0u));
    CHECK(verify(index).contains("list each archive file"));
    CHECK(verify(manifest()).contains(bof3::CookedAreaPath(0u)));
}

TEST_CASE("retail_adapter: negative ABI, malformed payloads, and invalid disc sources") {
    std::vector<FieldMap> areas(1);
    areas[0].area_id = "previous";
    Str err;
    CHECK_FALSE(engine_load_areas(nullptr, &areas, &err));
    CHECK_FALSE(engine_load_areas("missing-field-catalog.cue", &areas, &err));
    CHECK((areas.size() == 1 && areas[0].area_id == "previous"));

    char abi_err[256]{};
    Bof3ImporterByteView view{};
    CHECK(bof3_importer_open(nullptr, abi_err, sizeof(abi_err)) == nullptr);
    CHECK(abi_err[0] != '\0');
    CHECK(bof3_importer_open("/nonexistent/disc.cue", abi_err, sizeof(abi_err)) == nullptr);
    CHECK_FALSE(bof3_importer_read_chunk(nullptr, "cooked/bof3/header.bin", &view, abi_err, sizeof(abi_err)));
    CHECK_FALSE(bof3_importer_cook_zip(nullptr, nullptr, 0u, nullptr, abi_err, sizeof(abi_err)));
    CHECK_FALSE(bof3_importer_verify_zip("/nonexistent/missing.zip", abi_err, sizeof(abi_err)));
    bof3_importer_close(nullptr);

    CHECK_THROWS(bof3::assets::formats::ParseEmi({}));
    CHECK_THROWS(bof3::assets::formats::ParseEmi(std::vector<byte>(64, byte{0xAB})));
    std::vector<byte> trunc(2048, byte{0});
    trunc[0] = byte{0xE7};
    trunc[1] = byte{0x03};
    CHECK_THROWS(bof3::assets::formats::ParseEmi(trunc));
    const std::vector<byte> bad_packed{byte{0xFF}, byte{0xFF}, byte{0xFF}, byte{0xFF}, byte{0x80}};
    CHECK_THROWS(bof3::assets::formats::ParsePackedSprite(bad_packed));
    CHECK_THROWS(bof3::assets::formats::ParseArea(std::vector<byte>(64, byte{0xAB})));

    const fixtures::TemporaryDirectory temp;
    const auto dir = temp.Path();
    const auto bad_cue = dir / "broken.cue";
    fixtures::WriteTextFile(bad_cue,
                            "FILE \"missing_track.bin\" BINARY\n  TRACK 01 MODE2/2352\n    INDEX 01 00:00:00\n");
    CHECK_FALSE(DiscCueReader{}.Open("/nonexistent/openbof3_missing_disc.cue").has_value());
    CHECK_FALSE(DiscCueReader{}.Open(bad_cue.string()).has_value());
    std::vector<Str> media_names;
    u32 mid = 0;
    CHECK((engine_open_media(bad_cue.string().c_str(), &media_names, &err, &mid) == nullptr && !err.empty()));
    std::vector<sim::RenderImage> imgs;
    CHECK_FALSE(engine_load_sprites(bad_cue.string().c_str(), &imgs, &err));
    CHECK_FALSE(engine_load_enemies(bad_cue.string().c_str(), &imgs, &err));
    std::filesystem::create_directories(dir / "empty");
    CHECK_FALSE(DiscCueReader{}.Open((dir / "empty").string()).has_value());
    fixtures::WriteTextFile(dir / "multi/a.cue", "FILE \"a.bin\" BINARY\n");
    fixtures::WriteTextFile(dir / "multi/b.cue", "FILE \"b.bin\" BINARY\n");
    CHECK_FALSE(DiscCueReader{}.Open((dir / "multi").string()).has_value());
    fixtures::WriteTextFile(dir / "disc.chd", "MComprHD");
    CHECK_FALSE(DiscCueReader{}.Open((dir / "disc.chd").string()).has_value());
    std::filesystem::create_directories(dir / "bin_only/BIN");
    CHECK_FALSE(DiscCueReader{}.Open((dir / "bin_only").string()).has_value());
}

TEST_CASE("retail_parity: full disc inventory, C11 ABI, tables, UI art, world map, areas, and media") {
    std::vector<bof3::Ability> abilities(1);
    abilities[0].name = "old";
    Str error;
    CHECK_FALSE(engine_load_abilities(nullptr, &abilities, &error));
    CHECK(abilities[0].name == "old");

    const auto src_opt = fixtures::GetEnvOpt("BOF3_DISC");
    const auto out_opt = fixtures::GetEnvOpt("BOF3_ASSET_INVENTORY");
    if (!src_opt) {
        REQUIRE_MESSAGE(!out_opt.has_value(), "BOF3_ASSET_INVENTORY requires BOF3_DISC");
        return;
    }
    const char* source = src_opt->c_str();
    DiscCueReader disc;
    REQUIRE(disc.Open(source).has_value());

    // Inventory + consumer families + C11 importer ABI.
    auto files = disc.ListFiles();
    std::ranges::sort(files, {}, &DiscFileEntry::path);
    REQUIRE(files.size() == 887u);
    std::map<StrView, usize> fam;
    Counts totals;
    u64 iso_bytes = 0;
    usize arch_entries = 0;
    std::ostringstream manifest;
    manifest << "path\tlba\tiso_bytes\tdecoded_parts\n";
    for (const auto& f : files) {
        ++fam[ClassifyFamily(f.path)];
        iso_bytes += f.size;
        manifest << f.path << '\t' << f.lba << '\t' << f.size << '\t';
        const auto parts = AuditFile(disc, f);
        for (const auto& [id, cnt] : parts) {
            totals[id] += cnt;
            if (f.path.ends_with(".emi")) arch_entries += cnt;
            if (id != parts.begin()->first) manifest << ',';
            manifest << id << '=' << cnt;
        }
        manifest << '\n';
    }
    CHECK((fam["unknown"] == 0u && fam["areas"] == 200u && fam["benemy"] == 200u && fam["bgm"] == 81u &&
           fam["bmagic"] == 144u && fam["boss"] == 40u && fam["bplchar"] == 121u && fam["plchar"] == 38u &&
           fam["scenario"] == 25u && fam["etc"] == 22u && fam["battle"] == 9u && fam["boot_and_xa"] == 7u));
    CHECK((iso_bytes == 385249350 && arch_entries == 6344 && totals["audio-sector"] == 26599 &&
           totals["video-sector"] == 1011 && totals["other-sector"] == 32905 && totals["movie-frame"] == 231));
    if (out_opt) platform::ReplaceFile(*out_opt, manifest.view());

    char abi_err[256]{};
    Bof3ImporterByteView view{};
    Bof3ImporterHandle* h = bof3_importer_open(source, abi_err, sizeof(abi_err));
    REQUIRE_MESSAGE(h != nullptr, abi_err);
    REQUIRE(bof3_importer_read_chunk(h, "cooked/bof3/header.bin", &view, abi_err, sizeof(abi_err)));
    const auto hdr = bof3::DecodeCookedHeader({reinterpret_cast<const byte*>(view.data), view.size});
    CHECK((hdr.has_value() && hdr->schema == bof3::GameContent::kSchema && hdr->area_count > 0u));
    REQUIRE(bof3_importer_read_chunk(h, "cooked/bof3/areas/0024.bin", &view, abi_err, sizeof(abi_err)));
    const std::vector<u8> a24(view.data, view.data + view.size);
    REQUIRE(bof3_importer_read_chunk(h, "cooked/bof3/areas/0000.bin", &view, abi_err, sizeof(abi_err)));
    REQUIRE(bof3_importer_read_chunk(h, "cooked/bof3/areas/0024.bin", &view, abi_err, sizeof(abi_err)));
    CHECK((view.size == a24.size() && std::equal(a24.begin(), a24.end(), view.data)));
    CHECK_FALSE(bof3_importer_read_chunk(h, "cooked/bof3/unknown.bin", &view, abi_err, sizeof(abi_err)));
    bof3_importer_close(h);

    // Abilities, party, items, stores, prototype DB, UI art, world map.
    REQUIRE_MESSAGE(engine_load_abilities(source, &abilities, &error), error.c_str());
    CHECK((abilities.size() == 228 && abilities[70].name == "Heal" && abilities[118].name == "Burn" &&
           abilities[216].name == "Steal" && abilities.back().name == "MeteorStrike"));
    sim::PrototypeDb party;
    REQUIRE_MESSAGE(engine_load_party(source, &party, &error), error.c_str());
    CHECK((party.Count("character") == 7 && party.Count("master") == 17 && party.Count("dragon_gene") == 18 &&
           party.Count("dragon_splice") == 25 && party.Count("growth") == 693 &&
           party.find("character", "ryu")->numbers.at("hp") == 20 &&
           party.find("master", "bunyan")->numbers.at("intel_mod") == -3));

    std::vector<bof3::Item> items;
    REQUIRE_MESSAGE(engine_load_items(source, &items, &error), error.c_str());
    CHECK((items.size() == 306 && items[2].name == "Healing Herb" && items[91].name == "Dagger" &&
           items.back().name == "Fountain Pen"));
    std::vector<bof3::Shop> stores;
    REQUIRE_MESSAGE(engine_load_stores(source, &stores, &error), error.c_str());
    usize total_slots = 0;
    for (const auto& s : stores) total_slots += s.slots.size();
    CHECK((stores.size() == 40 && total_slots == 358 && !engine_load_stores(nullptr, &stores, &error)));

    sim::PrototypeDb db;
    const auto counts = LowerRetailTablesToPrototypes(disc, db);
    REQUIRE(counts.has_value());
    CHECK((counts->abilities == 228u && counts->enemies == 448u && counts->masters == 17u &&
           counts->dragon_genes == 18u && counts->items == 106u && counts->equipment == 200u && counts->shops == 40u &&
           counts->fishing_catalog == 24u));
    CHECK((db.Count("fairy") == 60 && db.Count("fish") == 22 && db.Count("fishing_spot") == 17 &&
           db.Count("manillo") == 55 && db.find("fairy", "0")->strings.at("name") == "Palce" &&
           db.find("fish", "76")->numbers.at("points") == 999));

    std::vector<sim::RenderImage> art;
    REQUIRE_MESSAGE(engine_load_art(source, &art, &error), error);
    CheckUiArt(art);
    CheckUiChrome(disc, art);

    bof3::GameContent wc;
    LoadWorldMap(disc, wc.world_map);
    CHECK((wc.world_map.regions.size() == 11 && wc.world_map.regions[0].area == 16 &&
           wc.world_map.regions[0].landmarks[1].area == 3));

    CheckGuardianWings(disc, "bin/world04/area165.emi");
    CheckGuardianWings(disc, "bin/world03/area120.emi");
    CheckAreasCorpus(source);

    sim::ContentPackage pkg{};
    REQUIRE_MESSAGE(engine_load_content(source, &pkg, &error), error.c_str());
    const auto& content = *static_cast<const bof3::GameContent*>(pkg.data.get());
    CHECK((content.areas.empty() && content.area_manifest.size() == 200u &&
           content.CatalogPtr()->find("character", "ryu") != nullptr));
    FieldMap dauna;
    REQUIRE_MESSAGE(content.LoadArea(24u, dauna, &error), error.c_str());
    CHECK((dauna.area_id == "area024" && dauna.width > 0u && !dauna.geometry.empty()));

    CheckMediaOverlaysAndFirstWords(source, disc);
}
