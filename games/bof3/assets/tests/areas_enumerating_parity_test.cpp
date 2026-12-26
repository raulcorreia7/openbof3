#include <bof3/assets/formats/area.hpp>
#include <bof3/assets/import/area_sprites.hpp>
#include <bof3/assets/import/catalog.hpp>
#include <bof3/assets/import/retail_adapter.hpp>
#include <bof3/assets/import/retail_tables.hpp>
#include <bof3/assets/schema/content.hpp>
#include <engine/sim/host_bridge.hpp>

#include <algorithm>
#include <array>
#include <cstdlib>
#include <doctest/doctest.h>
#include <filesystem>
#include <iostream>

namespace {

using namespace bof3::assets::import;
using bof3::FieldMap;

TEST_CASE("Field catalog preserves the previous scene on load failure") {
    std::vector<FieldMap> areas(1);
    areas.front().area_id = "previous";
    Str error;
    CHECK_FALSE(engine_load_areas(nullptr, &areas, &error));
    CHECK_FALSE(error.empty());
    CHECK_FALSE(engine_load_areas("missing-field-catalog.cue", &areas, &error));
    CHECK_FALSE(error.empty());
    REQUIRE(areas.size() == 1);
    CHECK(areas.front().area_id == "previous");
}

struct AreaTotals {
    usize tiles = 0;
    usize cells = 0;
    usize traversable = 0;
    usize ground = 0;
    usize ordinary = 0;
    usize units = 0;
    usize formations = 0;
    usize scripted = 0;
    usize faces = 0;
    usize animated_maps = 0;
    usize timelines = 0;
    usize keyframes = 0;
    usize patched_maps = 0;
    usize rated_zones = 0;
};

void CheckAreaSummary(const FieldMap& area, AreaTotals& totals) {
    CAPTURE(area.area_id);
    const usize count = usize{area.width} * area.height;
    REQUIRE(count > 0u);
    CHECK(area.tiles.size() == count);
    REQUIRE(area.grid.size() == count);
    CHECK(area.cell_flags.size() == count);
    CHECK(area.corner_heights.size() == count);
    CHECK((area.lifted_corner_heights.empty() || area.lifted_corner_heights.size() == count));
    CHECK(area.colors.size() == count);
    CHECK(area.atlas.size() == usize{area.atlas_width} * area.atlas_height * 4);
    const usize tile_slots = area.atlas.size() / (16 * 16 * 4);
    CHECK(usize{std::ranges::max(area.grid)} < tile_slots);
    if (!area.animations.empty()) ++totals.animated_maps;
    totals.timelines += area.animations.size();
    for (const auto& track : area.animations) {
        totals.keyframes += track.frames.size();
        REQUIRE_FALSE(track.frames.empty());
        CHECK(track.slot < tile_slots);
        CHECK(track.frames.back().first + 1 == track.period);
        CHECK(std::ranges::is_sorted(track.frames));
        CHECK(std::ranges::all_of(track.frames, [&](auto frame) { return frame.second < tile_slots; }));
    }
    totals.faces += area.geometry.size();
    CHECK(std::ranges::all_of(area.geometry, [&](const bof3::MapQuad& face) { return face.texture < tile_slots; }));
    totals.tiles += count;
    totals.cells += area.decoded_cell_count;
    totals.units += area.units.size();
    totals.formations += area.formations.size();
    for (const auto& formation : area.formations) {
        REQUIRE_FALSE(formation.empty());
        CHECK(std::ranges::max(formation) < area.units.size());
    }
    totals.scripted += area.scripted_formations.size();
    for (const auto& formation : area.scripted_formations) {
        REQUIRE_FALSE(formation.empty());
        REQUIRE(std::ranges::max(formation) < area.units.size());
        CHECK(std::ranges::any_of(formation, [&](u32 i) { return area.units[i].special_id != 0; }));
    }
    const auto open = std::ranges::count(area.tiles, 0);
    if (open > 0) ++totals.traversable;
    totals.ordinary += static_cast<usize>(std::ranges::count_if(area.cell_flags, bof3::IsCellOrdinary));
    totals.ground += static_cast<usize>(open);
    CHECK(area.formation_weights.size() == area.formations.size());
    if (!area.cell_patches.empty()) ++totals.patched_maps;
    for (const auto& z : area.music_zones) {
        if (z.encounter_rate > 0u) ++totals.rated_zones;
    }
}

void CheckArea075WaterEdges(const FieldMap& area075) {
    // Priority 08: AREA075 animates CLUT palettes (0x80) and its ABR=2 0x8000 semi-transparent
    // subtractive water-edge cell quads must NEVER bake opaque black (0,0,0,255).
    CHECK(area075.animations.size() >= 100u);
    const u32 cols = area075.atlas_width / 16u;
    usize checked_boundary_quads = 0;
    for (const auto& face : area075.geometry) {
        if (face.vertices[0].z < 47.0f || face.vertices[0].z > 55.0f || face.vertices[0].x > 22.0f) continue;
        const u32 sx = (face.texture % cols) * 16u;
        const u32 sy = (face.texture / cols) * 16u;
        bool any_opaque_black = false;
        for (u32 py = 0; py < 16u; ++py) {
            for (u32 px = 0; px < 16u; ++px) {
                const usize off = ((sy + py) * area075.atlas_width + (sx + px)) * 4u;
                const u8 r = std::to_integer<u8>(area075.atlas[off + 0]);
                const u8 g = std::to_integer<u8>(area075.atlas[off + 1]);
                const u8 b = std::to_integer<u8>(area075.atlas[off + 2]);
                const u8 a = std::to_integer<u8>(area075.atlas[off + 3]);
                if (a == 255u && r == 0u && g == 0u && b == 0u) any_opaque_black = true;
            }
        }
        CHECK_FALSE(any_opaque_black);
        ++checked_boundary_quads;
    }
    CHECK(checked_boundary_quads >= 30u);
}

void CheckArea024And067Models(const FieldMap& area024, const FieldMap& area067) {
    // Universal 3D AreaDefRow models: area024 (overlay-resident Chrysm meshes) and area067 (0x80117000 panel block),
    // plus multi-strip 0x80 CLUT animation frame-0 non-black verification on area024 wall lanterns & pit.
    CHECK(area024.models.size() >= 3u);
    CHECK(area024.models.front().quads.size() == 27u);
    CHECK_FALSE(area024.model_textures.empty());
    CHECK(area024.tile_blend.size() > 1000u);
    CHECK(area024.tile_blend.size() <= area024.atlas.size() / (16u * 16u * 4u));
    CHECK_FALSE(area024.animations.empty());
    const u32 cols24 = area024.atlas_width / 16u;
    usize non_black_anim_slots = 0u;
    for (const auto& track : area024.animations) {
        const u32 slot = track.frames.front().second;
        const u32 sx = (slot % cols24) * 16u;
        const u32 sy = (slot / cols24) * 16u;
        bool has_lit_pixel = false;
        for (u32 py = 0u; py < 16u && !has_lit_pixel; ++py) {
            for (u32 px = 0u; px < 16u; ++px) {
                const usize off = ((sy + py) * area024.atlas_width + (sx + px)) * 4u;
                const u8 r = std::to_integer<u8>(area024.atlas[off + 0u]);
                const u8 g = std::to_integer<u8>(area024.atlas[off + 1u]);
                const u8 b = std::to_integer<u8>(area024.atlas[off + 2u]);
                const u8 a = std::to_integer<u8>(area024.atlas[off + 3u]);
                if (a > 0u && (r > 0u || g > 0u || b > 0u)) {
                    has_lit_pixel = true;
                    break;
                }
            }
        }
        if (has_lit_pixel) ++non_black_anim_slots;
    }
    CHECK(non_black_anim_slots == area024.animations.size());
    CHECK(area067.models.size() >= 4u);
    CHECK_FALSE(area067.models.front().quads.empty());
    CHECK_FALSE(area067.model_textures.empty());
}

void CheckAreaGeometryAndAnimations(const std::vector<FieldMap>& areas) {
    const auto& mine_faces = areas.at(2).geometry;
    // Tile (52,13), grid 3, steps down on both the south and east.
    CHECK(std::ranges::any_of(mine_faces, [](const bof3::MapQuad& face) {
        return face.texture == 4 && face.vertices[0] == Vec3{52, 3.25f, 14} && face.vertices[2] == Vec3{52, 2.125f, 14};
    }));
    CHECK(std::ranges::any_of(mine_faces, [](const bof3::MapQuad& face) {
        return face.texture == 5 && face.vertices[0] == Vec3{53, 3.25f, 14} && face.vertices[3] == Vec3{53, 1.75f, 13};
    }));
    // Cell (40,39) carries a packed quad. Cell (37,26) uses fence opcode 0x46.
    CHECK(std::ranges::any_of(mine_faces, [](const bof3::MapQuad& face) {
        return face.vertices[0] == Vec3{40, 2.25f, 39} && face.vertices[3] == Vec3{41, 1.75f, 39};
    }));
    CHECK(std::ranges::any_of(mine_faces, [](const bof3::MapQuad& face) {
        return face.vertices[0] == Vec3{37, 2.25f, 26} && face.vertices[3] == Vec3{37, 1.75f, 27};
    }));
    // Verify AREA023 directional ladders and AREA015 one-way ledges using native float terrain & CellFlags.
    const auto& mt_glaus = areas.at(23);
    CHECK(std::ranges::count_if(mt_glaus.cell_flags,
                                [](bof3::CellFlags f) { return bof3::HasFlag(f, bof3::CellFlags::Ladder); }) == 8);
    CHECK(bof3::IsLadderFacingAllowed(mt_glaus.cell_flags.at(65u * mt_glaus.width + 27u), 3u));
    CHECK(bof3::IsLadderClimbUpAllowed(mt_glaus.cell_flags.at(65u * mt_glaus.width + 27u), 7u));
    const auto& manor = areas.at(15);
    CHECK(std::ranges::count_if(manor.cell_flags,
                                [](bof3::CellFlags f) { return bof3::HasFlag(f, bof3::CellFlags::Ledge); }) == 12);
    const auto ledge_step =
        bof3::SampleTerrainStep(manor.width, manor.height, manor.corner_heights, {29.0f, 16.5f}, 5u);
    CHECK(ledge_step.TooHigh());
    CHECK(bof3::SampleTerrainHeight(manor.width, manor.height, manor.corner_heights, {29.0f, 16.0f}) >
          bof3::SampleTerrainHeight(manor.width, manor.height, manor.corner_heights, {29.0f, 17.0f}));
    const auto& hazards = areas.at(103);
    REQUIRE(hazards.tiles.size() == hazards.cell_flags.size());
    CHECK(std::ranges::count_if(hazards.cell_flags,
                                [](bof3::CellFlags f) { return bof3::HasFlag(f, bof3::CellFlags::Hazard); }) == 847);
    CHECK(std::ranges::count(hazards.tiles, 0) == 2133);

    const auto& first = areas.front();
    CHECK(first.area_id == "area000");
    CHECK(areas.back().area_id == "area199");
    REQUIRE(first.width == 100u);
    REQUIRE(first.height == 80u);
    CHECK(first.tiles.at(255) == 0);
    CHECK(first.tiles.at(336) == 1);
    CHECK(first.grid.at(336) == 223);
    constexpr std::array<f32, 4> kSlope{10.0f / 16.0f, 8.0f / 16.0f, 8.0f / 16.0f, 8.0f / 16.0f};
    CHECK(first.corner_heights.at(336) == kSlope);
    // Area000, tile 223, bank 1, palette 4, U=16, V=0.
    const usize pixel = ((223 / 32) * first.atlas_width + 223 % 32) * 16 * 4;
    constexpr std::array<byte, 4> kSample{byte{90}, byte{139}, byte{41}, byte{255}};
    for (usize i = 0; i < kSample.size(); ++i) CHECK(first.atlas.at(pixel + i) == kSample[i]);
    // Animated terrain in area104 depends on initial copies into two otherwise blank texture rows.
    const auto& animated = areas.at(104);
    CHECK(animated.atlas.at(22 * 16 * 4 + 1) == byte{41});
    CHECK(animated.atlas.at((animated.atlas_width + 20) * 16 * 4 + 1) == byte{74});
    const auto water = std::ranges::find(animated.animations, 22u, &bof3::TileAnimation::slot);
    REQUIRE(water != animated.animations.end());
    REQUIRE(water->frames.size() == 3u);
    CHECK(water->gate_kind == bof3::TileAnimGate::Always);
    CHECK(water->period == 24u);
    CHECK(water->frames[0].first == 7u);
    CHECK(water->frames[0].second == 22u);
    CHECK(water->frames[1].first == 15u);
    CHECK(water->frames[2].first == 23u);
    const auto second = water->frames[1].second;
    const usize frame_pixel = ((second / 32) * animated.atlas_width + second % 32) * 16 * 4;
    CHECK(animated.atlas.at(frame_pixel + 1) == byte{49});
    CHECK(animated.atlas.at(frame_pixel + 2) == byte{82});
    CHECK(std::ranges::any_of(areas.at(38).animations, [](const bof3::TileAnimation& track) {
        return track.slot == 67 && track.gate_kind == bof3::TileAnimGate::LookOrShop && track.gate_flag == 0xfc01u &&
               track.period == 8;
    }));
}

void CheckAreaUnitsAndPlacements(const std::vector<FieldMap>& areas) {
    const auto& enemies = areas.at(3).units;
    REQUIRE(enemies.size() == 6u);
    CHECK(enemies.at(3).name == "Eye Goo");
    CHECK(enemies.at(3).hp == 12);
    const std::vector<u32> first_formation{3, 3, 3};
    CHECK(areas.at(3).formations.at(0) == first_formation);

    const auto& mine = areas.at(2);
    CHECK(mine.formations.empty());
    const std::vector<std::vector<u32>> opening{{0, 1}};
    CHECK(mine.scripted_formations == opening);
    CHECK(mine.units.at(0).name == "Worker");
    CHECK(mine.units.at(1).name == "Operator");
    const std::vector<std::vector<u32>> gaist{{0, 1, 1}};
    CHECK(areas.at(120).scripted_formations == gaist);
    CHECK(areas.at(120).units.at(1).name == "Torch");

    using bof3::Placement;
    using bof3::PlacementKind;
    const auto count_placements = [&](PlacementKind kind) {
        usize total = 0;
        for (const auto& area : areas)
            total += static_cast<usize>(std::ranges::count(area.placements, kind, &Placement::kind));
        return total;
    };
    // Catalog totals include mutually exclusive chapter and room branches.
    CHECK(count_placements(PlacementKind::Warp) == 1551u);
    CHECK(count_placements(PlacementKind::Entrance) == 156u);
    CHECK(count_placements(PlacementKind::Chest) == 302u);
    // Area003 has three destinations on the same doorway, selected in flag priority order.
    bof3::FieldStory route;
    const auto doorway = [&] {
        std::vector<u32> destinations;
        const auto& source_area = areas.at(3);
        for (const auto& warp : source_area.placements)
            if (warp.kind == PlacementKind::Warp && warp.position == Vec2(1.5f, 49.0f) &&
                warp.Active(route, source_area))
                destinations.push_back(warp.value);
        REQUIRE(destinations.size() == 1u);
        return destinations.front();
    };
    CHECK(doorway() == 5u);
    route.conditions.push_back(bof3::FieldStory::LocalFlag(2, 28));
    CHECK(doorway() == 11u);
    route.conditions.push_back(bof3::FieldStory::LocalFlag(2, 32));
    CHECK(doorway() == 12u);

    const auto& first = areas.front();
    const auto walker = std::ranges::find(first.placements, 1899u, &Placement::id);
    REQUIRE(walker != first.placements.end());
    REQUIRE(walker->waypoints.size() == 5u);
    CHECK(walker->route_loops);
    CHECK(walker->waypoints.front() == Vec2(32, 25));
    CHECK(walker->waypoints.back() == Vec2(32, 24));
    CHECK(walker->motion.Duration() > 0);

    const auto placement = [&](usize area, PlacementKind kind) -> const Placement& {
        const auto& rows = areas.at(area).placements;
        const auto found = std::ranges::find(rows, kind, &Placement::kind);
        REQUIRE(found != rows.end());
        return *found;
    };
    const auto& zenny = placement(1, PlacementKind::Chest);
    CHECK(zenny.item_proto_id == 0u);
    CHECK(zenny.value == 200u);
    const auto& item = placement(3, PlacementKind::Chest);
    CHECK(item.item_proto_id == ((u64{1} << 32u) | 39u));
    CHECK(item.image.rgba.empty());
    const auto& chest = placement(34, PlacementKind::Chest);
    CHECK(chest.item_proto_id == ((u64{1} << 32u) | 25u));
    CHECK(chest.position == Vec2(10, 29));
    CHECK(chest.image.width == 32u);
    CHECK(chest.opened.width == 40u);

    const auto& exit = placement(2, PlacementKind::Warp);
    CHECK(exit.value == 24u);
    CHECK(exit.position == Vec2(38.5f, 26.5f));
    CHECK(exit.half_extent == Vec2(1.5f, 0.5f));
    CHECK(exit.destination == Vec2(67, 28));
    CHECK(placement(2, PlacementKind::Entrance).position == Vec2(38, 27));
    const auto& lift = placement(2, PlacementKind::Actor);
    CHECK(lift.position == Vec2(51.5f, 65.5f));
    CHECK(lift.talk_ref == 32u);
}

void CheckMonsterSprites(const char* source, const std::vector<FieldMap>& areas) {
    Str error;
    std::vector<sim::RenderImage> monsters;
    REQUIRE_MESSAGE(engine_load_enemies(source, &monsters, &error), error.c_str());
    // 105 direct references and 70 scripted opponents, including both Torch slots from AREA120.
    CHECK(std::ranges::count_if(monsters, [](const auto& image) { return !image.rgba.empty(); }) == 175);
    CHECK(monsters.at(118).width == 30);
    CHECK(monsters.at(118).height == 32);
    for (const auto& area : areas) {
        for (const auto& unit : area.units) {
            CAPTURE(unit.name);
            const auto& image = monsters.at(unit.id);
            REQUIRE(image.rgba.size() == usize{image.width} * image.height * 4);
            CHECK(std::ranges::contains(image.rgba, byte{255}));
        }
    }
    const auto center = [&](u32 id) {
        const auto& image = monsters.at(id);
        const usize offset = ((usize{image.height} / 2) * image.width + image.width / 2) * 4;
        return image.rgba.at(offset);
    };
    // Red channel from an independent texel sample for each CLUT mode.
    CHECK(center(41) == byte{115});  // Amalgam
    CHECK(center(23) == byte{41});   // Eye Goo
    CHECK(center(6) == byte{57});    // Tricker
    CHECK(center(118) == byte{65});  // Torch
    CHECK(center(181) == byte{115}); // Myria
    CHECK(monsters.at(181).width == 302);
    CHECK(monsters.at(181).height == 319);
    CHECK(monsters.at(23).rgba != monsters.at(24).rgba);
    CHECK(monsters.at(425).width == 228);
    CHECK(monsters.at(425).height == 186);
}

void CheckPartySprites(const char* source) {
    Str error;
    std::vector<sim::RenderImage> sprites;
    REQUIRE_MESSAGE(engine_load_sprites(source, &sprites, &error), error.c_str());
    REQUIRE(sprites.size() >= 64u);
    CHECK(sprites.at(47).rgba != sprites.at(0).rgba);
    CHECK(sprites.at(47).rgba != sprites.at(48).rgba);
    CHECK(sprites.at(48).rgba != sprites.at(49).rgba);
    CHECK(sprites.at(43).rgba != sprites.at(44).rgba);
    CHECK(sprites.at(44).rgba != sprites.at(45).rgba);
    CHECK(sprites.at(46).rgba != sprites.at(35).rgba);
    for (usize i = 27; i < sprites.size(); ++i) {
        const auto& image = sprites[i];
        REQUIRE(image.rgba.size() == usize{image.width} * image.height * 4);
        CHECK(std::ranges::contains(image.rgba, byte{255}));
        if (i < 34) CHECK(image.rgba != sprites[i - 27].rgba);
    }
    for (usize i = 0; i < 7; ++i) {
        const auto& image = sprites[i];
        REQUIRE(image.rgba.size() == usize{image.width} * image.height * 4);
        CHECK(std::ranges::contains(image.rgba, byte{255}));
        CHECK(image.rgba != sprites[i + 9].rgba);
        CHECK(sprites[i + 9].rgba != sprites[i + 18].rgba);
    }
    CHECK(std::ranges::contains(sprites.at(7).rgba, byte{255}));
    CHECK(std::ranges::contains(sprites.at(8).rgba, byte{255}));
    CHECK(sprites.at(7).rgba != sprites.at(8).rgba);
    CHECK(sprites.front().width == 24);
    CHECK(sprites.front().height == 40);
}

void CheckMessagesAndBattleAnimations(const char* source, std::vector<FieldMap> areas) {
    DiscCueReader disc;
    REQUIRE(disc.Open(source).has_value());
    bof3::GameContent content;
    content.areas = std::move(areas);
    LoadSystemMessages(disc, content);
    REQUIRE(content.system_messages.size() == 309);
    CHECK(content.system_messages[0x02] == "You found:\n{item}");
    CHECK(content.system_messages[0xd5].empty());
    CHECK(content.system_messages[0xf8] == "I feel something...\nSomething incredibly\npowerful...The Brood?");
    CHECK(content.system_messages[0xf9] == "{hero_name} hears the voice\nof The Brood sealed\nin the chrysm");
    CHECK(content.system_messages[0xfa] == "You found the\n{gene} gene!");
    LoadBattleParty(disc, content);
    LoadEnemyArt(disc, content);
    const auto& clips = content.enemy_animations;
    const auto has_idle = [](const auto& action) { return action.idle.Sample(0) != nullptr; };
    const auto has_attack = [](const auto& action) { return action.attack.Sample(0) != nullptr; };
    CHECK(std::ranges::count_if(clips, has_idle) == 177);
    CHECK(std::ranges::count_if(clips, has_attack) == 106);
    CHECK(std::ranges::count_if(content.party_animations, has_idle) == 31);
    CHECK(std::ranges::count_if(content.party_animations, has_attack) == 31);
    CHECK(content.party_animations.at(27).idle.Duration() == 18);
    CHECK(content.party_animations.at(27).attack.Duration() == 19);
    CHECK(content.party_animations.at(38).attack.Duration() == 16);
    CHECK(content.party_animations.at(46).idle.Duration() == 16);
    CHECK(content.party_animations.at(46).attack.Duration() == 35);
    const auto& goo = clips.at(23);
    CHECK(goo.idle.Duration() == 22);
    CHECK(goo.idle.Sample(0) == goo.idle.Sample(1));
    CHECK(goo.idle.Sample(0) != goo.idle.Sample(2));
    CHECK(goo.idle.Sample(0) == goo.idle.Sample(22));
    CHECK(goo.attack.Duration() == 20);
    CHECK(goo.attack.Sample(19) == goo.attack.Sample(200));
    CHECK(clips.at(1125).attack.Duration() == 35);
    const auto& myria = clips.at(181).idle;
    REQUIRE(myria.frames.size() == 8);
    CHECK(myria.Duration() == 40);
    CHECK(myria.frames[0].rgba != myria.frames[1].rgba);
    // Balio and Sunder share standing pixels across chapters. Their local
    // actor records differ, including Sunder's final hold on action ten.
    for (usize i = 0; i < 2; ++i) {
        const auto& early = content.areas.at(11).units.at(i);
        const auto& late = content.areas.at(41).units.at(i);
        CHECK(early.id == late.id);
        CHECK(early.sprite_id != late.sprite_id);
        CHECK(content.enemies.at(early.sprite_id).rgba == content.enemies.at(late.sprite_id).rgba);
    }
    const AreaSprites first_duel(ReadArchive(disc, "bin/world00/area011.emi"));
    const AreaSprites second_duel(ReadArchive(disc, "bin/world01/area041.emi"));
    CHECK(first_duel.Animation(68, 10).Duration() == 24);
    CHECK(second_duel.Animation(321, 10).Duration() == 19);
    for (const auto& area : content.areas)
        for (const auto& unit : area.units) {
            CAPTURE(unit.name);
            CHECK(has_idle(clips.at(unit.sprite_id)));
        }
}

TEST_CASE("All USA field archives decode through the client adapter") {
    const char* source = std::getenv("BOF3_DISC");
    if (!source || *source == '\0') {
        std::cout << "[games_bof3_areas_enumerating_parity] BOF3_DISC unset; skipping disc area enumeration.\n";
        return;
    }

    std::vector<FieldMap> areas;
    Str error;
    REQUIRE_MESSAGE(engine_load_areas(source, &areas, &error), error.c_str());
    REQUIRE(areas.size() == 200u);

    AreaTotals totals;
    for (const auto& area : areas) CheckAreaSummary(area, totals);

    std::cout << "[games_bof3_areas_enumerating_parity] maps=" << areas.size() << " cells=" << totals.cells
              << " tiles=" << totals.tiles << " traversable=" << totals.traversable << " units=" << totals.units
              << '\n';
    CHECK(totals.tiles == 1263531u);
    CHECK(totals.faces == 99535u);
    CHECK(totals.animated_maps == 117u);
    // Multi-strip 0x80 CLUT rules touching the same tile are combined into one LCM timeline per slot.
    CHECK(totals.timelines == 12754u);
    CHECK(totals.keyframes == 85921u);
    CHECK(totals.patched_maps > 0u);
    CHECK(totals.rated_zones > 0u);
    CHECK(totals.cells == 26219u);
    CHECK(totals.formations == 544u);
    CHECK(totals.scripted == 55u);
    CHECK(totals.ordinary == 275084u);
    CHECK(totals.ground == 282435u);
    CHECK(totals.traversable == 191u);
    CHECK(totals.units == 448u);

    CheckArea075WaterEdges(areas.at(75));
    CheckArea024And067Models(areas.at(24), areas.at(67));
    CheckAreaGeometryAndAnimations(areas);
    CheckAreaUnitsAndPlacements(areas);
    CheckMonsterSprites(source, areas);
    CheckPartySprites(source);
    CheckMessagesAndBattleAnimations(source, std::move(areas));
}

TEST_CASE("engine_load_content boots lazily and decodes area024 on demand") {
    const char* source = std::getenv("BOF3_DISC");
    if (!source || *source == '\0') return;
    sim::ContentPackage pkg{};
    Str error;
    const bool loaded = engine_load_content(source, &pkg, &error);
    REQUIRE_MESSAGE(loaded, error);
    REQUIRE(pkg.schema == bof3::GameContent::kSchema);
    REQUIRE(pkg.data != nullptr);
    const auto& content = *static_cast<const bof3::GameContent*>(pkg.data.get());
    CHECK(content.areas.empty());
    CHECK(content.area_manifest.size() == 200u);
    REQUIRE(content.CatalogPtr() != nullptr);
    CHECK(content.CatalogPtr()->find("character", "ryu") != nullptr);
    CHECK(content.CatalogPtr()->find("growth", "ryu_1") != nullptr);
    CHECK(content.CatalogPtr()->find("fairy", "0") != nullptr);
    bof3::FieldMap dauna;
    REQUIRE_MESSAGE(content.LoadArea(24u, dauna, &error), error.c_str());
    CHECK(dauna.area_id == "area024");
    CHECK(dauna.width > 0u);
    CHECK(dauna.height > 0u);
    CHECK_FALSE(dauna.geometry.empty());
}

} // namespace
