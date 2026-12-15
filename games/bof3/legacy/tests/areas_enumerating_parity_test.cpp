#include <bof3/compat/cell.hpp>
#include <bof3/compat/height.hpp>
#include <bof3/content.hpp>
#include <bof3/legacy/retail_adapter.hpp>
#include <bof3/legacy/retail_tables.hpp>
#include <content/retail/area.hpp>
#include <engine/sim/host_bridge.hpp>

#include "../src/area_sprites.hpp"
#include "../src/catalog.hpp"

#include <algorithm>
#include <array>
#include <cstdlib>
#include <doctest/doctest.h>
#include <filesystem>
#include <iostream>

namespace {

using namespace bof3::legacy;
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
    for (const auto& area : areas) {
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
        CHECK(usize{std::ranges::max(area.grid)} < area.atlas.size() / (16 * 16 * 4));
        if (!area.animations.empty()) ++animated_maps;
        timelines += area.animations.size();
        for (const auto& track : area.animations) {
            keyframes += track.frames.size();
            REQUIRE_FALSE(track.frames.empty());
            CHECK(track.slot < area.atlas.size() / (16 * 16 * 4));
            CHECK(track.frames.back().first + 1 == track.period);
            CHECK(std::ranges::is_sorted(track.frames));
            CHECK(std::ranges::all_of(track.frames,
                                      [&](auto frame) { return frame.second < area.atlas.size() / (16 * 16 * 4); }));
        }
        faces += area.geometry.size();
        CHECK(std::ranges::all_of(area.geometry, [&](const bof3::MapQuad& face) {
            return face.texture < area.atlas.size() / (16 * 16 * 4);
        }));
        tiles += count;
        cells += area.decoded_cell_count;
        units += area.units.size();
        formations += area.formations.size();
        for (const auto& formation : area.formations) {
            REQUIRE_FALSE(formation.empty());
            CHECK(std::ranges::max(formation) < area.units.size());
        }
        scripted += area.scripted_formations.size();
        for (const auto& formation : area.scripted_formations) {
            REQUIRE_FALSE(formation.empty());
            REQUIRE(std::ranges::max(formation) < area.units.size());
            CHECK(std::ranges::any_of(formation, [&](u32 i) { return area.units[i].special_id != 0; }));
        }
        const auto open = std::ranges::count(area.tiles, 0);
        if (open > 0) ++traversable;
        ordinary += static_cast<usize>(std::ranges::count_if(area.cell_flags, bof3::is_cell_ordinary));
        ground += static_cast<usize>(open);
    }

    std::cout << "[games_bof3_areas_enumerating_parity] maps=" << areas.size() << " cells=" << cells
              << " tiles=" << tiles << " traversable=" << traversable << " units=" << units << '\n';
    CHECK(tiles == 1263531u);
    CHECK(faces == 99535u);
    CHECK(animated_maps == 117u);
    CHECK(timelines == 14197u);
    CHECK(keyframes == 84054u);
    usize patched_maps = 0;
    usize rated_zones = 0;
    for (const auto& area : areas) {
        CHECK(area.formation_weights.size() == area.formations.size());
        if (!area.cell_patches.empty()) ++patched_maps;
        for (const auto& z : area.music_zones) {
            if (z.encounter_rate > 0u) ++rated_zones;
        }
    }
    CHECK(patched_maps > 0u);
    CHECK(rated_zones > 0u);
    // Priority 08: AREA075 animates CLUT palettes (0x80) and its ABR=2 0x8000 semi-transparent
    // subtractive water-edge cell quads must NEVER bake opaque black (0,0,0,255).
    const auto& area075 = areas.at(75);
    CHECK(area075.animations.size() >= 100u);
    {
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
                                [](bof3::CellFlags f) { return bof3::has_flag(f, bof3::CellFlags::Ladder); }) == 8);
    CHECK(bof3::is_ladder_facing_allowed(mt_glaus.cell_flags.at(65u * mt_glaus.width + 27u), 3u));
    CHECK(bof3::is_ladder_climb_up_allowed(mt_glaus.cell_flags.at(65u * mt_glaus.width + 27u), 7u));
    const auto& manor = areas.at(15);
    CHECK(std::ranges::count_if(manor.cell_flags,
                                [](bof3::CellFlags f) { return bof3::has_flag(f, bof3::CellFlags::Ledge); }) == 12);
    const auto ledge_step =
        bof3::sample_terrain_step(manor.width, manor.height, manor.corner_heights, {29.0f, 16.5f}, 5u);
    CHECK(ledge_step.too_high());
    CHECK(bof3::sample_terrain_height(manor.width, manor.height, manor.corner_heights, {29.0f, 16.0f}) >
          bof3::sample_terrain_height(manor.width, manor.height, manor.corner_heights, {29.0f, 17.0f}));
    CHECK(cells == 26219u);
    CHECK(formations == 544u);
    CHECK(scripted == 55u);
    CHECK(ordinary == 275084u);
    CHECK(ground == 282435u);
    const auto& hazards = areas.at(103);
    REQUIRE(hazards.tiles.size() == hazards.cell_flags.size());
    CHECK(std::ranges::count_if(hazards.cell_flags,
                                [](bof3::CellFlags f) { return bof3::has_flag(f, bof3::CellFlags::Hazard); }) == 847);
    CHECK(std::ranges::count(hazards.tiles, 0) == 2133);
    CHECK(traversable == 191u);
    CHECK(units == 448u);

    const auto& first = areas.front();
    CHECK(first.area_id == "area000");
    CHECK(areas.back().area_id == "area199");
    REQUIRE(first.width == 100u);
    REQUIRE(first.height == 80u);
    CHECK(first.tiles.at(255) == 0);
    CHECK(first.tiles.at(336) == 1);
    CHECK(first.grid.at(336) == 223);
    constexpr std::array<f32, 4> slope{10.0f / 16.0f, 8.0f / 16.0f, 8.0f / 16.0f, 8.0f / 16.0f};
    CHECK(first.corner_heights.at(336) == slope);
    // Area000, tile 223, bank 1, palette 4, U=16, V=0.
    const usize pixel = ((223 / 32) * first.atlas_width + 223 % 32) * 16 * 4;
    constexpr std::array<byte, 4> sample{byte{90}, byte{139}, byte{41}, byte{255}};
    for (usize i = 0; i < sample.size(); ++i) CHECK(first.atlas.at(pixel + i) == sample[i]);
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
        return track.slot == 67 && track.gate_kind == bof3::TileAnimGate::Always && track.period == 8;
    }));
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
    CHECK(count_placements(PlacementKind::Shop) == 97u);
    CHECK(count_placements(PlacementKind::Inn) == 58u);
    CHECK(count_placements(PlacementKind::Gene) == 13u);
    const auto& mountain = areas.at(123);
    const auto crystal = std::ranges::find(mountain.placements, PlacementKind::Gene, &bof3::Placement::kind);
    REQUIRE(crystal != mountain.placements.end());
    CHECK(crystal->value == 14u);
    CHECK(crystal->sprite == 633u);
    CHECK(crystal->position == Vec2(16, 17));
    bof3::FieldStory discovery;
    CHECK(crystal->active(discovery, mountain));
    for (const u32 leader : {0u, 1u, 4u, 7u, 9u, 10u}) {
        discovery.leader = leader;
        const auto* line = crystal->line(discovery, mountain, false);
        REQUIRE(line);
        const auto* callback = crystal->line(discovery, mountain, true);
        if (leader == 0 || leader == 7) {
            CHECK(line->system_message == 0xf9u);
            REQUIRE(callback);
            CHECK(callback->scene_object == 0x26u);
        } else {
            CHECK(line->system_message == 0xf8u);
            CHECK_FALSE(callback);
        }
    }
    discovery.conditions.push_back(0x100e);
    CHECK_FALSE(crystal->active(discovery, mountain));
    // Area003 has three destinations on the same doorway, selected in flag priority order.
    bof3::FieldStory route;
    const auto doorway = [&] {
        std::vector<u32> destinations;
        const auto& source_area = areas.at(3);
        for (const auto& warp : source_area.placements)
            if (warp.kind == PlacementKind::Warp && warp.position == Vec2(1.5f, 49.0f) &&
                warp.active(route, source_area))
                destinations.push_back(warp.value);
        REQUIRE(destinations.size() == 1u);
        return destinations.front();
    };
    CHECK(doorway() == 5u);
    route.conditions.push_back(bof3::FieldStory::local_flag(2, 28));
    CHECK(doorway() == 11u);
    route.conditions.push_back(bof3::FieldStory::local_flag(2, 32));
    CHECK(doorway() == 12u);

    const auto walker = std::ranges::find(first.placements, 1899u, &Placement::id);
    REQUIRE(walker != first.placements.end());
    REQUIRE(walker->waypoints.size() == 5u);
    CHECK(walker->route_loops);
    CHECK(walker->waypoints.front() == Vec2(32, 25));
    CHECK(walker->waypoints.back() == Vec2(32, 24));
    CHECK(walker->motion.duration() > 0);

    const auto placement = [&](usize area, PlacementKind kind) -> const Placement& {
        const auto& rows = areas.at(area).placements;
        const auto found = std::ranges::find(rows, kind, &Placement::kind);
        REQUIRE(found != rows.end());
        return *found;
    };
    const auto& shop = placement(0, PlacementKind::Shop);
    CHECK(shop.position == Vec2(30, 71));
    CHECK(shop.sprite == 511u);
    CHECK(shop.message({}, first) == 8u);
    CHECK_FALSE(shop.image.rgba.empty());
    const auto& inn = placement(0, PlacementKind::Inn);
    CHECK(inn.value == 3u);
    bof3::FieldStory story;
    story.chapter = 1;
    story.room = 4;
    CHECK_FALSE(shop.active(story, first));
    CHECK(inn.active(story, first));
    CHECK(inn.message(story, first) == 7u);
    story.conditions = {0x0901};
    CHECK(inn.message(story, first) == 5u);

    // In chapter two, setting local bit 54 replaces the shopkeeper's service with conversation.
    story.chapter = 2;
    story.room = 2;
    story.conditions.clear();
    const auto shopkeeper = [&] -> const Placement& {
        const auto found = std::ranges::find_if(first.placements, [&](const Placement& actor) {
            return actor.sprite == 511u && actor.position == shop.position && actor.active(story, first);
        });
        REQUIRE(found != first.placements.end());
        return *found;
    };
    CHECK_FALSE(shop.active(story, first));
    CHECK(shopkeeper().kind == PlacementKind::Shop);
    story.conditions.push_back(bof3::FieldStory::local_flag(1, 54));
    CHECK(shopkeeper().kind == PlacementKind::Shop);
    story.conditions.push_back(bof3::FieldStory::local_flag(2, 54));
    CHECK(shopkeeper().kind == PlacementKind::Actor);
    CHECK(shopkeeper().message(story, first) == 20u);
    story.chapter = 4;
    CHECK(shopkeeper().kind == PlacementKind::Shop);
    CHECK(shopkeeper().message(story, first) == 64u);
    // Action-only placements alternate at one position. Other actors preserve text and action together.
    story.chapter = 1;
    story.room = 0;
    story.conditions = {bof3::FieldStory::local_flag(1, 58)};
    const auto action = [&] {
        for (const auto& actor : first.placements)
            if (actor.position == Vec2(26, 22) && actor.active(story, first)) return actor.action(story, first);
        return Opt<u32>{};
    };
    CHECK(action() == 6u);
    story.conditions.push_back(bof3::FieldStory::local_flag(1, 61));
    CHECK(action() == 8u);
    story.chapter = 8;
    const auto quest = std::ranges::find(first.placements, 2202u, &Placement::id);
    REQUIRE(quest != first.placements.end());
    CHECK(quest->message(story, first) == 84u);
    CHECK(quest->action(story, first) == 1u);
    story.conditions.push_back(bof3::FieldStory::local_flag(8, 11));
    CHECK_FALSE(quest->active(story, first));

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
    CHECK(lift.message_index == 32u);

    // Verify all 13 field-acquired dragon genes exist at their exact retail area with the exact gene index.
    // Together with the 5 scenario-granted genes (0=Flame & 6=Defender in SCENA03, 3=Shadow & 16=Fusion in SCENA08,
    // 17=Infinity in SCENA13), all 18 genes (mask 0x3FFFF) are accounted for.
    constexpr std::array<std::pair<usize, u32>, 13> kFieldGeneRoutes{{
        {54u, 10u},  // Thorn (AREA054)
        {67u, 1u},   // Frost (AREA067)
        {75u, 12u},  // Mutant (AREA075)
        {77u, 7u},   // Eldritch (AREA077)
        {93u, 11u},  // Reverse (AREA093)
        {100u, 2u},  // Thunder (AREA100)
        {103u, 8u},  // Miracle (AREA103)
        {105u, 9u},  // Gross (AREA105)
        {114u, 13u}, // Question (AREA114)
        {117u, 5u},  // Force (AREA117)
        {123u, 14u}, // Trance (AREA123)
        {145u, 15u}, // Failure (AREA145)
        {146u, 4u},  // Radiance (AREA146)
    }};
    u32 covered_gene_mask = (1u << 0u) | (1u << 3u) | (1u << 6u) | (1u << 16u) | (1u << 17u);
    for (const auto& [area_idx, expected_gene] : kFieldGeneRoutes) {
        CAPTURE(area_idx);
        CAPTURE(expected_gene);
        const auto& spots = areas.at(area_idx).placements;
        const auto found = std::ranges::find_if(
            spots, [&](const Placement& p) { return p.kind == PlacementKind::Gene && p.value == expected_gene; });
        CHECK_MESSAGE(found != spots.end(), "missing expected field dragon gene placement");
        if (found != spots.end()) covered_gene_mask |= (1u << expected_gene);
    }
    CHECK(covered_gene_mask == 0x3FFFFu);

    std::vector<engine::sim::RenderImage> monsters;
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

    std::vector<engine::sim::RenderImage> sprites;
    REQUIRE_MESSAGE(engine_load_sprites(source, &sprites, &error), error.c_str());
    REQUIRE(sprites.size() == 64);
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

    DiscCueReader disc;
    REQUIRE(disc.open(source).has_value());
    bof3::GameContent content;
    content.areas = std::move(areas);
    load_system_messages(disc, content);
    REQUIRE(content.system_messages.size() == 309);
    CHECK(content.system_messages[0x02].empty());
    CHECK(content.system_messages[0xd5].empty());
    CHECK(content.system_messages[0xf8] == "I feel something...\nSomething incredibly\npowerful...The Brood?");
    CHECK(content.system_messages[0xf9] == "{hero_name} hears the voice\nof The Brood sealed\nin the chrysm");
    CHECK(content.system_messages[0xfa] == "You found the\n{gene} gene!");
    load_battle_party(disc, content);
    load_enemy_art(disc, content);
    const auto& clips = content.enemy_animations;
    const auto has_idle = [](const auto& action) { return action.idle.sample(0) != nullptr; };
    const auto has_attack = [](const auto& action) { return action.attack.sample(0) != nullptr; };
    CHECK(std::ranges::count_if(clips, has_idle) == 177);
    CHECK(std::ranges::count_if(clips, has_attack) == 106);
    CHECK(std::ranges::count_if(content.party_animations, has_idle) == 31);
    CHECK(std::ranges::count_if(content.party_animations, has_attack) == 31);
    CHECK(content.party_animations.at(27).idle.duration() == 18);
    CHECK(content.party_animations.at(27).attack.duration() == 19);
    CHECK(content.party_animations.at(38).attack.duration() == 16);
    CHECK(content.party_animations.at(46).idle.duration() == 16);
    CHECK(content.party_animations.at(46).attack.duration() == 35);
    const auto& goo = clips.at(23);
    CHECK(goo.idle.duration() == 22);
    CHECK(goo.idle.sample(0) == goo.idle.sample(1));
    CHECK(goo.idle.sample(0) != goo.idle.sample(2));
    CHECK(goo.idle.sample(0) == goo.idle.sample(22));
    CHECK(goo.attack.duration() == 20);
    CHECK(goo.attack.sample(19) == goo.attack.sample(200));
    CHECK(clips.at(1125).attack.duration() == 35);
    const auto& myria = clips.at(181).idle;
    REQUIRE(myria.frames.size() == 8);
    CHECK(myria.duration() == 40);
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
    const AreaSprites first_duel(read_archive(disc, "bin/world00/area011.emi"));
    const AreaSprites second_duel(read_archive(disc, "bin/world01/area041.emi"));
    CHECK(first_duel.animation(68, 10).duration() == 24);
    CHECK(second_duel.animation(321, 10).duration() == 19);
    for (const auto& area : content.areas)
        for (const auto& unit : area.units) {
            CAPTURE(unit.name);
            CHECK(has_idle(clips.at(unit.sprite_id)));
        }

    // Full 200-area (1,263,531-tile) 0-drift native vs compat oracle verification:
    // verifies CellFlags walkability/ladders/split-layers and float heightfield & step rise on real disc layouts.
    auto area_files = disc.list_files(".emi");
    std::erase_if(area_files, [](const DiscFileEntry& f) {
        return !std::filesystem::path(f.path).filename().string().starts_with("area");
    });
    std::ranges::sort(area_files, {}, &DiscFileEntry::path);
    REQUIRE(area_files.size() == content.areas.size());

    usize verified_tiles = 0;
    usize verified_samples = 0;
    usize cell_mismatches = 0;
    usize height_mismatches = 0;
    usize step_mismatches = 0;
    std::vector<std::array<i8, 4>> raw_corners;
    std::vector<i8> raw_offsets;
    for (usize a = 0; a < area_files.size(); ++a) {
        const auto archive = read_archive(disc, area_files[a].path);
        const auto parsed = content::retail::parse_area(entry(archive, content::retail::usa_addresses.map));
        const auto& layout = parsed.layout();
        const auto& area = content.areas[a];
        REQUIRE(area.width == layout.width);
        REQUIRE(area.height == layout.height);
        REQUIRE(area.cell_flags.size() == layout.tiles.size());

        raw_corners.resize(layout.tiles.size());
        for (usize i = 0; i < layout.tiles.size(); ++i) {
            const u8 code = layout.tiles[i].code;
            const auto flags = area.cell_flags[i];
            if (bof3::has_flag(flags, bof3::CellFlags::Blocked) != bof3::compat::cell_is_blocked(code)) {
                ++cell_mismatches;
            }
            if (bof3::is_cell_ordinary(flags) != (code == 0u)) {
                ++cell_mismatches;
            }
            if (bof3::has_flag(flags, bof3::CellFlags::Ladder)) {
                for (u8 facing = 0u; facing < 8u; ++facing) {
                    if (bof3::is_ladder_facing_allowed(flags, facing) !=
                            bof3::compat::ladder_accepts_facing(code, facing) ||
                        bof3::is_ladder_climb_up_allowed(flags, facing) !=
                            bof3::compat::ladder_accepts_climb_up(code, facing)) {
                        ++cell_mismatches;
                    }
                }
            }
            if (i > 0u) {
                if (bof3::is_split_layer_passable(area.cell_flags[i - 1u], flags) !=
                    bof3::compat::player_split_layer_passable(layout.tiles[i - 1u].code, code)) {
                    ++cell_mismatches;
                }
            }
            raw_corners[i] = layout.tiles[i].corners;
            ++verified_tiles;
        }
        raw_offsets.resize(layout.heights.size());
        for (usize i = 0; i < layout.heights.size(); ++i) {
            raw_offsets[i] = static_cast<i8>(std::to_integer<u8>(layout.heights[i]));
        }

        // Sample cell centers, half-cell edges, and corners across every tile (including lift offsets where present).
        const u32 stride_y = std::max(1u, area.height / 16u);
        const u32 stride_x = std::max(1u, area.width / 16u);
        const bool has_lift = !raw_offsets.empty();
        for (u32 y = 0; y < area.height; y += stride_y) {
            for (u32 x = 0; x < area.width; x += stride_x) {
                for (const f32 fx : {0.0f, 0.5f}) {
                    for (const f32 fy : {0.0f, 0.5f}) {
                        const Vec2 pos{static_cast<f32>(x) + fx, static_cast<f32>(y) + fy};
                        const i32 fix_x = static_cast<i32>(pos.x * 65536.0f);
                        const i32 fix_y = static_cast<i32>(pos.y * 65536.0f);
                        for (const bool lift : {false, true}) {
                            if (lift && !has_lift) continue;
                            const auto& active_corners = lift ? area.lifted_corner_heights : area.corner_heights;
                            const f32 nat_h = bof3::sample_terrain_height(area.width, area.height, active_corners, pos);
                            const i16 ora_h = bof3::compat::sample_area_height(area.width, area.height, raw_corners,
                                                                               raw_offsets, fix_x, fix_y, lift);
                            if (nat_h != static_cast<f32>(ora_h) / 512.0f) ++height_mismatches;
                            for (u8 mode = 0u; mode < 8u; mode += 3u) {
                                const auto nat_s =
                                    bof3::sample_terrain_step(area.width, area.height, active_corners, pos, mode);
                                const auto ora_s = bof3::compat::sample_area_step_height(
                                    area.width, area.height, raw_corners, raw_offsets, fix_x, fix_y, mode, lift);
                                if (nat_s.is_step != ora_s.is_step || nat_s.too_high() != ora_s.too_high() ||
                                    nat_s.rise_tiles != static_cast<f32>(ora_s.height) / 512.0f) {
                                    ++step_mismatches;
                                }
                            }
                            ++verified_samples;
                        }
                    }
                }
            }
        }
    }
    CHECK(verified_tiles == 1263531u);
    CHECK(verified_samples > 100000u);
    CHECK(cell_mismatches == 0u);
    CHECK(height_mismatches == 0u);
    CHECK(step_mismatches == 0u);
}

} // namespace
