#include <bof3/field_worldmap.hpp>
#include <bof3/scenario_dialogue_menus.hpp>
#include <engine/sim/luau_host.hpp>

#include "../src/field.hpp"
#include "../src/session.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <doctest/doctest.h>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <stdexcept>
#include <vector>

namespace {

using namespace bof3;
using namespace engine::core;
using namespace engine::sim;

Str read_file_str(const std::filesystem::path& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) throw std::runtime_error("failed to read file: " + path.string());
    std::ostringstream ss;
    ss << in.rdbuf();
    return ss.str();
}

TEST_CASE("field_worldmap_parity_test: test_field_traversal_ladders_followers_and_actions") {
    SimWorld world;
    register_field_pipelines(world);

    // 1. RW-11: AreaRegistry, walkmesh, warp_to_area with Teleported cut-snap
    AreaRegistry registry;
    AreaDef cedar{"cedar_woods", 32u, 32u, {}, std::vector<u8>(32u * 32u, 0u)};
    cedar.walkmesh_cells[5u * 32u + 5u] = 1u; // blocked rock cell
    registry.register_area(std::move(cedar));
    registry.register_area(AreaDef{"mcneil_village", 40u, 40u, {}, std::vector<u8>(40u * 40u, 0u)});

    REQUIRE_MESSAGE(is_cell_walkable(*registry.find("cedar_woods"), 4u, 5u), "open cell must be walkable");
    REQUIRE_MESSAGE(!is_cell_walkable(*registry.find("cedar_woods"), 5u, 5u), "blocked cell must not be walkable");

    // 2. RW-13: Uncapped 6-member party follower chain + leader switch
    PartyRoster roster;
    for (u32 i = 0; i < 6u; ++i) {
        const entt::entity member = world.registry().create();
        world.registry().emplace<ActorStats>(member, ActorStats{150, 150, 30, 30, 25, 15, 16, 14, 5, {}});
        world.registry().emplace<Transform>(member, Transform{Vec3{2.0f, 0.0f, 2.0f}});
        party_add_member(world, roster, member, true);
    }
    REQUIRE_MESSAGE(roster.active.size() == 6u, "uncapped field party must support 6 active members");

    FieldArea area{"cedar_woods", 32u, 32u, Vec3{2.0f, 0.0f, 2.0f}};
    REQUIRE_MESSAGE(warp_to_area(world, registry, area, roster, "mcneil_village", Vec3{10.0f, 0.0f, 12.0f}),
                    "warp_to_area failed");
    REQUIRE_MESSAGE((area.area_id == "mcneil_village" && world.registry().all_of<Teleported>(roster.active[0])),
                    "warp must update FieldArea and set Teleported cut-snap tag");

    PartyFollowerChain chain{};
    for (u32 step = 0; step < 30u; ++step) {
        const Vec3 p{10.0f + static_cast<f32>(step) * 0.25f, 0.0f, 12.0f};
        world.registry().get<Transform>(roster.active[0]).position = p;
        record_leader_breadcrumb(chain, p);
        update_follower_chain(world, roster, chain);
    }
    const f32 lead_x = world.registry().get<Transform>(roster.active[0]).position.x;
    const f32 tail_x = world.registry().get<Transform>(roster.active[5]).position.x;
    REQUIRE_MESSAGE((lead_x > tail_x && tail_x > 10.5f), "6-member follower chain did not follow leader");

    const entt::entity prev_second = roster.active[1];
    REQUIRE_MESSAGE((switch_party_leader(roster, 1u) && roster.active[0] == prev_second), "switch_party_leader failed");

    // 3. RW-12: Ladder climbing state machine
    const std::array<LadderVolume, 1> ladders{LadderVolume{Vec3{15.0f, 0.0f, 12.0f}, 4.0f, 1.0f}};
    Vec3 climber_pos{15.0f, 0.0f, 12.0f};
    LadderClimbState climb{};
    for (u32 i = 0; i < 90u; ++i) {
        step_ladder_climb(climber_pos, climb, ladders, 1.0f, 1.0f / 60.0f);
    }
    REQUIRE_MESSAGE((climber_pos.y >= 3.99f && !climb.climbing), "ladder climb did not reach top and dismount cleanly");

    // 4. RW-14: Personal Field Actions (Ryu Slash, Peco Bash, Garr Push, Rei Picklock, Momo Cannon, Roll/Dash)
    FieldActionTarget bush{"bush_1"_id, TargetKind::Bush, Vec3{1.0f, 0.0f, 1.0f}};
    FieldActionTarget tree{"tree_1"_id, TargetKind::Tree, Vec3{2.0f, 0.0f, 1.0f}};
    FieldActionTarget rock{"rock_1"_id, TargetKind::HeavyRock, Vec3{3.0f, 0.0f, 1.0f}};
    FieldActionTarget door{"door_1"_id, TargetKind::LockedDoor, Vec3{4.0f, 0.0f, 1.0f}};
    FieldActionTarget wall{"wall_1"_id, TargetKind::CrackedWall, Vec3{5.0f, 0.0f, 1.0f}};
    FieldActionTarget crate{"crate_1"_id, TargetKind::Crate, Vec3{6.0f, 0.0f, 1.0f}};

    REQUIRE_MESSAGE((execute_field_action(world, FieldActionKind::Slash, bush) && bush.destroyed), "Ryu slash failed");
    REQUIRE_MESSAGE((execute_field_action(world, FieldActionKind::Bash, tree) && tree.activated), "Peco bash failed");
    REQUIRE_MESSAGE((execute_field_action(world, FieldActionKind::Push, rock) && rock.position.x > 3.5f),
                    "Garr push failed");
    REQUIRE_MESSAGE((execute_field_action(world, FieldActionKind::Picklock, door) && door.activated),
                    "Rei picklock failed");
    REQUIRE_MESSAGE((execute_field_action(world, FieldActionKind::Cannon, wall) && wall.destroyed),
                    "Momo cannon failed");
    REQUIRE_MESSAGE((execute_field_action(world, FieldActionKind::Roll, crate) && crate.activated),
                    "Roll action failed");
    REQUIRE_MESSAGE(execute_field_action(world, FieldActionKind::Dash, crate), "Dash action failed");

    // 5. RW-16: Deterministic Encounter Zones on RngHub
    EncounterZone zone{"cedar_enc"_id, 0.25f, 0.0f, {"form_goblins"_id, "form_eyegoos"_id, "form_rippers"_id}};
    RngHub rng1(0x1337ULL);
    RngHub rng2(0x1337ULL);
    EncounterZone zone2 = zone;
    EncounterRollResult r1{};
    EncounterRollResult r2{};
    for (u32 s = 0; s < 10u; ++s) {
        r1 = step_encounter_danger(world, zone, rng1, 0.5f);
        r2 = step_encounter_danger(world, zone2, rng2, 0.5f);
        if (r1.triggered) break;
    }
    REQUIRE_MESSAGE((r1.triggered && r2.triggered && r1.formation_id == r2.formation_id),
                    "encounter zone roll not deterministic");

    // 6. RW-17..19: Actor spawning, locomotion (route/wander) & facing interactions
    ActorLocomotion route_loc{LocomotionMode::Route, 4.0f, 0.0f, {Vec3{4.0f, 0.0f, 0.0f}, Vec3{0.0f, 0.0f, 0.0f}}};
    const entt::entity npc = spawn_field_actor(world, "villager_route", Vec3{0.0f, 0.0f, 0.0f}, std::move(route_loc));
    const entt::entity block =
        spawn_field_actor(world, "push_block", Vec3{1.5f, 0.0f, 0.0f}, ActorLocomotion{},
                          Interactable{"block_1"_id, InteractionKind::PushBlock, 2.5f, "se.rock_slide"_id, 50, false});

    for (u32 i = 0; i < 30u; ++i) {
        step_actor_locomotion(world, 1.0f / 60.0f);
    }
    REQUIRE_MESSAGE(world.registry().get<Transform>(npc).position.x > 1.5f, "route actor locomotion did not advance");

    const entt::entity hit = probe_interactable(world, Vec3{0.0f, 0.0f, 0.0f}, Vec3{1.0f, 0.0f, 0.0f});
    REQUIRE_MESSAGE(hit == block, "facing probe did not detect push block");
    const InteractionResult ires = trigger_interaction(world, hit, Vec3{1.0f, 0.0f, 0.0f});
    REQUIRE_MESSAGE((ires.triggered && ires.emitted_se_id == "se.rock_slide"_id && ires.popup_value == 50 &&
                     world.registry().get<Transform>(block).position.x > 2.4f),
                    "interaction push/SE/popup mismatch");

    // 7. RW-34: Camp rest, talk, save & exit
    world.registry().get<ActorStats>(roster.active[0]).hp = 12;
    CampSession camp{};
    enter_camp(camp, area);
    camp_rest_and_talk(world, camp, roster, "talk.rei_cedar"_id);
    Inventory inv;
    inv.zenny = 900;
    SkillInkBank notes;
    DragonGeneBank genes;
    camp_save(world, camp, area, roster, inv, notes, genes);
    exit_camp(camp, area);
    REQUIRE_MESSAGE((!camp.active && camp.last_save.has_value() && camp.talk_triggers_fired.size() == 1u &&
                     world.registry().get<ActorStats>(roster.active[0]).hp ==
                         world.registry().get<ActorStats>(roster.active[0]).max_hp),
                    "camp rest/talk/save/exit mismatch");
}

TEST_CASE("field_worldmap_parity_test: test_widescreen_camera_luau_mod_and_worldmap_dlc") {
    SimWorld world;
    register_field_pipelines(world);

    // 1. Live Luau custom camera + custom area mod!
    LuauHost luau(world);
    const Str mod_data = R"luau(
data.extend({
    { type = "area", id = "mod_sky_sanctuary", width = 64, height = 64 },
})
)luau";
    const Str mod_ctrl = R"luau(
rules.add("bof3.camera_fov_mod", "wide_cinematic_fov", "after", 10, function(val, cancelled)
    return val + 8.0, cancelled
end)
)luau";
    const std::array<ModScriptSet, 1> mods{ModScriptSet{"mod.sky_camera", mod_data, {}, {}, mod_ctrl}};
    REQUIRE_MESSAGE((luau.run_stage1_data(mods).has_value() && luau.run_stage2_control(mods).has_value()),
                    "Luau custom camera/area mod failed");

    AreaRegistry registry;
    registry.sync_custom_areas_from_prototypes(luau.prototypes());
    REQUIRE_MESSAGE((registry.find("mod_sky_sanctuary") != nullptr && registry.find("mod_sky_sanctuary")->width == 64u),
                    "Luau custom area mod not registered");

    // 2. RW-15: Camera framing across 4:3, 16:9, 21:9, 32:9, and portrait with ZERO clipping!
    CameraRig rig{};
    step_camera_rig(rig, Vec3{10.0f, 0.0f, 10.0f}, 0.2f, 0.0f, true, 1.0f / 60.0f);
    step_camera_rig(rig, Vec3{12.0f, 0.0f, 10.0f}, 0.0f, 0.0f, false, 1.0f / 60.0f);

    const std::array<ViewportRect, 5> viewports{{
        {1024u, 768u},  // 4:3
        {1920u, 1080u}, // 16:9
        {2560u, 1080u}, // 21:9
        {3840u, 1080u}, // 32:9
        {1080u, 1920u}, // portrait
    }};
    for (const ViewportRect vp : viewports) {
        const CameraFrameResult frame = compute_camera_framing(world, rig, vp, 0.5f, 8.0f);
        REQUIRE_MESSAGE((frame.visible_world_width >= 7.99f && frame.visible_world_height >= 7.99f),
                        "camera framing clipped min world span");
        REQUIRE_MESSAGE(frame.vfov_deg >= 57.5f, "Luau custom camera FOV mod did not apply");
    }

    // 3. RW-44: WorldMapGraph + Location Guide + Secret Spot + Camp/Fairy Village + Additive DLC Island!
    WorldMapGraph wmap;
    wmap.add_node(WorldMapNode{"cedar_woods", "Cedar Woods", WorldNodeKind::Dungeon, Vec2{10.0f, 10.0f}, true, true});
    wmap.add_node(WorldMapNode{"mcneil", "McNeil Village", WorldNodeKind::Town, Vec2{20.0f, 15.0f}, true, true});
    wmap.add_node(
        WorldMapNode{"fairy_village", "Fairy Village", WorldNodeKind::FairyVillage, Vec2{30.0f, 12.0f}, false, false});
    wmap.add_node(
        WorldMapNode{"secret_fishing", "Secret Spot", WorldNodeKind::SecretSpot, Vec2{25.0f, 22.0f}, true, true});
    wmap.add_node(
        WorldMapNode{"dlc_aurora_isle", "Aurora Isle (DLC)", WorldNodeKind::DlcIsland, Vec2{80.0f, 40.0f}, true, true});
    wmap.add_edge("cedar_woods", "mcneil");
    wmap.add_edge("mcneil", "fairy_village");
    wmap.add_edge("mcneil", "secret_fishing");
    wmap.add_edge("mcneil", "dlc_aurora_isle");
    wmap.current_node_id = "cedar_woods";

    REQUIRE_MESSAGE(wmap.travel_to("mcneil"), "world map travel to mcneil failed");
    REQUIRE_MESSAGE(!wmap.travel_to("fairy_village"), "locked node must block travel");
    wmap.unlock_node("fairy_village");
    REQUIRE_MESSAGE((wmap.travel_to("fairy_village") && wmap.travel_to("mcneil")),
                    "unlocked Fairy Village travel failed");
    REQUIRE_MESSAGE(wmap.travel_to("dlc_aurora_isle"), "additive DLC island travel failed");
    REQUIRE_MESSAGE(wmap.list_location_guide().size() == 5u, "Location Guide count mismatch");

    // 4. Verify vanilla_caps clamps field follower party to 3
    LuauHost caps_luau(world);
    const std::array<ModScriptSet, 1> caps_mods{
        ModScriptSet{"bof3.vanilla_caps", {}, {}, {}, read_file_str(VANILLA_CAPS_LUAU)}};
    REQUIRE_MESSAGE(caps_luau.run_stage2_control(caps_mods).has_value(), "vanilla_caps failed");
    PartyRoster capped_roster;
    for (u32 i = 0; i < 5u; ++i) {
        party_add_member(world, capped_roster, world.registry().create(), true);
    }
    REQUIRE_MESSAGE((capped_roster.active.size() == 3u && capped_roster.reserve.size() == 2u),
                    "vanilla_caps did not clamp field party to 3");
}

TEST_CASE("field exploration keeps interactions, collision and camera-relative controls in sync") {
    SimWorld world;
    register_field_pipelines(world);
    FieldArea area;
    Exploration field;
    PartyRoster roster;
    Inventory inventory;
    party_add_member(world, roster, world.registry().create());

    FieldMap grid;
    grid.area_id = "dev_gym";
    grid.width = grid.height = 11;
    grid.tiles.assign(grid.width * grid.height, 0);
    for (u32 z = 0; z < grid.height; ++z) grid.tiles[z * grid.width + 9] = 1;
    grid.corner_heights.resize(grid.tiles.size(), {1.0f, 1.0f, 1.0f, 1.0f});
    grid.grid.resize(grid.tiles.size(), 1);
    grid.atlas_width = 48;
    grid.atlas_height = 16;
    grid.atlas.resize(48 * 16 * 4, byte{255});
    grid.animations.push_back({1, 4, {{1, 1}, {3, 2}}});
    grid.units.emplace_back();
    grid.scripted_formations = {{0}};
    REQUIRE(enter_field(field, world, area, roster, grid));
    CHECK(field.encounters.formations.empty());
    const auto step = [&](u32 held, u32 pressed, f32 dt) {
        return step_field(field, world, area, roster, inventory, {held, pressed}, dt);
    };
    const Vec3 origin = area.player_pos;
    REQUIRE(origin.y == 1);
    REQUIRE(step(HostInputRight, 0, 0.8f) == FieldEvent::None);
    CHECK(area.player_pos.x > origin.x);
    CHECK(area.player_pos.z < origin.z);
    CHECK(world.registry().get<Transform>(roster.active.front()).position == area.player_pos);
    REQUIRE(step(0, HostInputConfirm, 0) == FieldEvent::None);
    REQUIRE(inventory.zenny == 150);

    const Vec3 saved = area.player_pos;
    REQUIRE(enter_field(field, world, area, roster, grid, true));
    REQUIRE(area.player_pos == saved);
    REQUIRE(step(0, HostInputConfirm, 0) == FieldEvent::None);
    CHECK(inventory.zenny == 150);
    REQUIRE(step(HostInputRight, HostInputNext, 2.0f) == FieldEvent::None);
    CHECK(area.player_pos.x > saved.x);
    CHECK(area.player_pos.z > saved.z);
    CHECK(area.player_pos.x < 9);

    RenderFrameOutput frame;
    draw_field(field, world, area, roster, frame, {720, 1280});
    REQUIRE_FALSE(frame.triangles.empty());
    REQUIRE_FALSE(frame.labels.empty());
    REQUIRE_FALSE(frame.images.empty());
    CHECK(frame.images.front().view.data() == grid.atlas.data());
    CHECK(frame.triangles.front().texture == 1);
    CHECK(frame.triangles.front().uv_a == Vec2(16, 0));
    CHECK(frame.triangles.front().uv_b == Vec2(32, 0));
    const auto sample = [&](u64 ticks) {
        RenderFrameOutput animated;
        draw_field(field, world, area, roster, animated, {720, 1280}, FieldView::Play, static_cast<f64>(ticks) / 60.0);
        REQUIRE_FALSE(animated.triangles.empty());
        return animated.triangles.front().uv_a;
    };
    CHECK(sample(3) == Vec2(16, 0));
    CHECK(sample(4) == Vec2(32, 0));
    CHECK(sample(8) == Vec2(16, 0));
    grid.animations.front().gate_kind = TileAnimGate::LocalFlag;
    grid.animations.front().gate_bank = 0u;
    grid.animations.front().gate_flag = FieldStory::local_flag(0u, 1u);
    grid.animations.front().gate_negated = false;
    CHECK(sample(4) == Vec2(16, 0));
    field.story.conditions.push_back(FieldStory::local_flag(0, 1));
    CHECK(sample(4) == Vec2(32, 0));
    RenderFrameOutput background;
    draw_field(field, world, area, roster, background, {720, 1280}, FieldView::Background);
    CHECK_FALSE(background.triangles.empty());
    CHECK(background.labels.empty());
    CHECK(background.images.size() == 1);

    grid.tiles.assign(grid.tiles.size(), 1);
    REQUIRE(enter_field(field, world, area, roster, grid));
    CHECK(field.preview);
    const Vec3 preview = area.player_pos;
    CHECK(step(HostInputRight, 0, 1.0f) == FieldEvent::None);
    CHECK(area.player_pos == preview);
    CHECK(step(0, HostInputConfirm, 0) == FieldEvent::Warp);
}

TEST_CASE("World map entry avoids isolated thresholds and preserves explicit warp and save targets") {
    SimWorld world;
    register_field_pipelines(world);
    FieldArea area;
    Exploration field;
    PartyRoster roster;
    FieldMap grid;
    grid.area_id = "threshold";
    grid.width = grid.height = 10;
    grid.tiles.assign(100, 0);
    grid.cell_flags.assign(100, CellFlags::None);
    for (usize index = 10; index < 20; ++index) grid.tiles[index] = 1;
    std::fill_n(grid.cell_flags.begin(), 10, CellFlags::Threshold);
    grid.placements = {{PlacementKind::Entrance, {3.5f, 0.5f}}};
    REQUIRE(enter_field(field, world, area, roster, grid));
    CHECK(area.player_pos.z >= 2.0f);
    REQUIRE(enter_field(field, world, area, roster, grid, false, Vec2{3.5f, .5f}));
    CHECK(area.player_pos == Vec3(3.5f, 0, .5f));
    REQUIRE(enter_field(field, world, area, roster, grid, true));
    CHECK(area.player_pos == Vec3(3.5f, 0, .5f));
    grid.cell_flags[4] = CellFlags::None;
    REQUIRE(enter_field(field, world, area, roster, grid));
    CHECK(area.player_pos == Vec3(3.5f, 0, .5f));
    grid.cell_flags[4] = CellFlags::Threshold;
    grid.tiles[13] = 0;
    REQUIRE(enter_field(field, world, area, roster, grid));
    CHECK(area.player_pos == Vec3(3.5f, 0, .5f));
}

TEST_CASE("decoded placements select arrivals, individual chest flags, dialogue and warp destinations") {
    SimWorld world;
    register_field_pipelines(world);
    FieldArea area;
    Exploration field;
    PartyRoster roster;
    Inventory inventory;
    FieldMap grid;
    grid.area_id = "courtyard";
    grid.width = grid.height = 10;
    grid.tiles.assign(grid.width * grid.height, 0);
    grid.tiles[35] = 1;
    grid.messages = {"", "Welcome"};
    grid.placements = {{PlacementKind::Entrance, {1.5f, 1.5f}},        {PlacementKind::Chest, {1.5f, 1.5f}, 42, 0, 100},
                       {PlacementKind::Chest, {8.5f, 1.5f}, 43, 0, 2}, {PlacementKind::Warp, {4.5f, 8.5f}, 44, 0, 17},
                       {PlacementKind::Actor, {8.5f, 8.5f}, 45},       {PlacementKind::Shop, {3.5f, 3.5f}, 46, 0, 7}};
    ItemCatalog items;
    items.add(ItemDef{1, "Herb"});
    grid.placements[2].item_proto_id = (1ULL << 32u) | 3u;
    grid.placements[3].destination = {5.5f, 3.5f};
    grid.placements[3].half_extent = {3.5f, 0.5f};
    grid.placements[4].message_index = 1;
    auto& sprite = grid.placements[4].image;
    sprite.width = sprite.height = 4;
    sprite.rgba.resize(64, byte{255});
    const auto confirm = [&] {
        return step_field(field, world, area, roster, inventory, {0, HostInputConfirm}, 0, &items);
    };
    REQUIRE(enter_field(field, world, area, roster, grid));
    CHECK(area.player_pos == Vec3(1.5f, 0, 1.5f));
    CHECK(confirm() == FieldEvent::None);
    CHECK(inventory.zenny == 100);
    REQUIRE(enter_field(field, world, area, roster, grid, false, Vec2{8.5f, 1.5f}));
    CHECK(confirm() == FieldEvent::None);
    CHECK(inventory.items.at(1) == 2);
    CHECK(field.message == "Found 2 Herb");
    REQUIRE(enter_field(field, world, area, roster, grid));
    CHECK(confirm() == FieldEvent::None);
    CHECK(inventory.zenny == 100);
    REQUIRE(enter_field(field, world, area, roster, grid, false, Vec2{1.5f, 8.5f}));
    CHECK(confirm() == FieldEvent::Warp);
    CHECK(field.destination == "area017");
    REQUIRE(enter_field(field, world, area, roster, grid, false, field.destination_position));
    CHECK(glm::distance(area.player_pos, Vec3{5.5f, 0, 3.5f}) == doctest::Approx(1.0));
    grid.tiles[23] = 1; // Service counter
    REQUIRE(enter_field(field, world, area, roster, grid, false, Vec2{3.5f, 1.25f}));
    CHECK(confirm() == FieldEvent::Shop);
    CHECK(field.service_id == 7u);
    REQUIRE(enter_field(field, world, area, roster, grid, false, Vec2{8.5f, 8.5f}));
    CHECK_FALSE(field.service_id.has_value());
    CHECK(confirm() == FieldEvent::Talk);
    CHECK(field.message_index == 1);
    RenderFrameOutput frame;
    draw_field(field, world, area, roster, frame, {});
    REQUIRE(frame.images.size() == 1);
    CHECK(frame.images.front().view.data() == sprite.rgba.data());

    grid.placements[1].opened = sprite;
    REQUIRE(enter_field(field, world, area, roster, grid));
    RenderFrameOutput collected;
    draw_field(field, world, area, roster, collected, {});
    CHECK(std::ranges::any_of(collected.images, [&](const RenderImage& image) {
        return image.view.data() == grid.placements[1].opened.rgba.data();
    }));
}

TEST_CASE("field actions persist collision changes, switch leaders and refresh guarded actors") {
    SimWorld world;
    register_field_pipelines(world);
    FieldArea area;
    Exploration field;
    PartyRoster roster;
    Inventory inventory;
    FieldStory story;
    SceneDispatch dispatch;
    for (const auto* name : {"Rei", "Ryu", "Garr", "Nina"}) {
        const auto e = world.registry().create();
        world.registry().emplace<MemberName>(e, MemberName{name});
        party_add_member(world, roster, e);
    }
    FieldMap grid;
    grid.area_id = "forest";
    grid.width = grid.height = 10;
    grid.tiles.assign(100, 0);
    grid.messages = {"", "Welcome", "Ready"};
    grid.placements = {{PlacementKind::Entrance, {2.5f, 2.5f}},
                       {PlacementKind::Decoration, {2.5f, 3.5f}, 1},
                       {PlacementKind::Actor, {2.5f, 2.5f}, 2},
                       {PlacementKind::Warp, {8.5f, 8.5f}, 3}};
    grid.music_zones.push_back({{0, 0}, {5, 5}, 1, 0, {}});
    grid.music_zones.push_back({{5, 5}, {10, 10}, 2, 0, {}});
    auto& obstacle = grid.placements[1];
    obstacle.target = TargetKind::Bush;
    auto& npc = grid.placements[2];
    npc.guard.clauses.push_back({{0x021c}, false});
    npc.dialogue.push_back({{}, 1});
    npc.dialogue.push_back({{{{{0x021d}, false}}}, 2});
    npc.speed = 1;
    npc.waypoints = {{3.5f, 2.5f}, {2.5f, 2.5f}};
    grid.placements[3].return_to_previous = true;
    const auto step = [&](u32 key, f32 dt = 0) {
        return step_field(field, world, area, roster, inventory, {0, key}, dt, nullptr, story, &dispatch);
    };
    REQUIRE(enter_field(field, world, area, roster, grid));
    CHECK(field.story.room == 1u);
    CHECK(field.story.test(0x0b04, 0, 1));       // Rei, portrait 2
    CHECK_FALSE(field.story.test(0x0b02, 0, 1)); // Garr
    CHECK(step(HostInputConfirm) == FieldEvent::None);
    CHECK(step(HostInputAction) == FieldEvent::None);
    CHECK_FALSE(is_cell_walkable(field.map, 2, 3));
    world.registry().get<MemberName>(roster.active.at(1)).alias = "Nina";
    CHECK(step(HostInputLeader) == FieldEvent::None);
    CHECK(world.registry().get<MemberName>(roster.active.front()).name == "Ryu");
    CHECK(field.message.ends_with("Nina"));
    CHECK(field.story.test(0x0b00, 0, 1));
    CHECK_FALSE(field.story.test(0x0b01, 0, 1));
    const auto ryu = roster.active.front();
    world.registry().emplace<FieldAppearance>(ryu, FieldAppearance::ryu_pajamas);
    CHECK(step(0) == FieldEvent::None);
    CHECK(field.story.test(0x0b09, 0, 1));
    CHECK_FALSE(field.story.test(0x0b00, 0, 1));
    world.registry().remove<FieldAppearance>(ryu);
    CHECK(step(HostInputAction) == FieldEvent::None);
    CHECK(is_cell_walkable(field.map, 2, 3));
    REQUIRE(enter_field(field, world, area, roster, grid));
    CHECK(is_cell_walkable(field.map, 2, 3));
    story.conditions.push_back(0x021c);
    CHECK(step(HostInputConfirm, 0.5f) == FieldEvent::Talk);
    CHECK(field.message_index == 1);
    auto actors = world.registry().view<Transform, Interactable>();
    REQUIRE(actors.begin() != actors.end());
    CHECK(actors.get<Transform>(*actors.begin()).position.x == 3.0f);
    CHECK(step(0, 0.5f) == FieldEvent::None);
    CHECK(actors.get<Transform>(*actors.begin()).position.x == 3.5f);
    CHECK(step(0, 1.0f) == FieldEvent::None);
    CHECK(actors.get<Transform>(*actors.begin()).position.x == 2.5f);
    CHECK(step(0, 0.5f) == FieldEvent::None);
    CHECK(actors.get<Transform>(*actors.begin()).position.x == 2.5f);
    story.conditions.push_back(0x021d);
    CHECK(step(HostInputConfirm) == FieldEvent::Talk);
    CHECK(field.message_index == 2);
    npc.dialogue = {{{}, std::nullopt, 17u}};
    story.conditions.pop_back();
    CHECK(step(HostInputConfirm) == FieldEvent::Talk);
    CHECK(field.message_index == grid.messages.size());
    CHECK(field.action_index == 17u);
    obstacle.target = TargetKind::HeavyRock;
    obstacle.id = 4;
    REQUIRE(enter_field(field, world, area, roster, grid));
    CHECK(step(HostInputLeader) == FieldEvent::None);
    CHECK(step(HostInputAction) == FieldEvent::None);
    CHECK(is_cell_walkable(field.map, 2, 3));
    CHECK_FALSE(is_cell_walkable(field.map, 2, 4));
    REQUIRE(enter_field(field, world, area, roster, grid, false, Vec2{8.5f, 8.5f}));
    CHECK_FALSE(is_cell_walkable(field.map, 2, 4));
    CHECK(step(HostInputConfirm) == FieldEvent::None);
    CHECK(field.story.room == 2u);
    dispatch.push_return_point("forest", {1.5f, 0, 7.5f});
    CHECK(step(HostInputConfirm) == FieldEvent::Warp);
    CHECK(field.return_to_previous);
    CHECK(field.destination == "forest");
    CHECK(field.destination_position == Vec2(1.5f, 7.5f));
}

TEST_CASE("field traversal enforces height cliffs, one-way ledges, directional ladders and camera save restore") {
    SimWorld world;
    register_field_pipelines(world);
    PartyRoster roster;
    const auto ryu = world.registry().create();
    const auto rei = world.registry().create();
    world.registry().emplace<MemberName>(ryu, MemberName{"Ryu"});
    world.registry().emplace<MemberName>(rei, MemberName{"Rei"});
    party_add_member(world, roster, ryu);
    party_add_member(world, roster, rei);

    // 10x6 test map:
    // - Columns 0..3: upper terrace h=48 (y=3.0)
    // - Column 4: cliff drop to h=24 (y=1.5), except:
    //   * row 2: 0xB3 directional ladder at (3, 2) linking upper (2, 2) h=48 <-> lower (4, 2) h=24
    //   * row 4: 0x70 one-way ledge at (3, 4) h=48 -> (4, 4) h=24
    FieldMap grid;
    grid.area_id = "test_heights";
    grid.width = 10;
    grid.height = 6;
    const usize count = usize{grid.width} * grid.height;
    grid.tiles.assign(count, 0u);
    grid.cell_flags.assign(count, CellFlags::None);
    grid.corner_heights.resize(count, {1.5f, 1.5f, 1.5f, 1.5f});
    grid.grid.assign(count, 1u);
    grid.atlas_width = 16;
    grid.atlas_height = 16;
    grid.atlas.assign(16 * 16 * 4, byte{255});
    for (u32 y = 0; y < grid.height; ++y) {
        for (u32 x = 0; x < 4; ++x) {
            grid.corner_heights[y * grid.width + x] = {3.0f, 3.0f, 3.0f, 3.0f};
        }
    }
    // Ladder at (3, 2): facing 3 (east) to descend, opposite facing 7 (west) to ascend.
    grid.cell_flags[2 * grid.width + 3] = CellFlags::Blocked | CellFlags::Ladder | ladder_facing_flag(3u);
    grid.tiles[2 * grid.width + 3] = 1u;
    // One-way jump-down ledge at (3, 4) y=3.0 -> (4, 4) y=1.5.
    grid.cell_flags[4 * grid.width + 3] = CellFlags::Ledge;
    grid.cell_flags[4 * grid.width + 4] = CellFlags::Ledge;

    FieldArea area;
    Exploration field;
    Inventory inventory;
    REQUIRE(enter_field(field, world, area, roster, grid, false, Vec2{4.5f, 1.5f}));
    CHECK(area.player_pos.y == doctest::Approx(1.5f));

    // Stepping west (-x) into the sheer cliff at row 1 (h=24 -> h=48) is blocked.
    for (int i = 0; i < 20; ++i) {
        CHECK(step_field(field, world, area, roster, inventory, {HostInputUp | HostInputLeft, 0}, 0.05f) ==
              FieldEvent::None);
    }
    CHECK(area.player_pos.x >= 4.0f);

    // Stepping west into the 0xB3 ladder at (3, 2) climbs up from h=24 (1.5) to h=48 (3.0) with follower trailing.
    REQUIRE(enter_field(field, world, area, roster, grid, false, Vec2{4.2f, 2.5f}));
    for (int i = 0; i < 30; ++i) {
        CHECK(step_field(field, world, area, roster, inventory, {HostInputUp | HostInputLeft, 0}, 0.05f) ==
              FieldEvent::None);
    }
    CHECK(area.player_pos.x < 3.0f);
    CHECK(area.player_pos.y == doctest::Approx(3.0f));
    CHECK(world.registry().get<Transform>(rei).position.y > 1.5f);

    // Stepping east back down the same 0xB3 ladder descends cleanly from h=48 (3.0) to h=24 (1.5).
    for (int i = 0; i < 35; ++i) {
        CHECK(step_field(field, world, area, roster, inventory, {HostInputDown | HostInputRight, 0}, 0.05f) ==
              FieldEvent::None);
    }
    CHECK(area.player_pos.x >= 4.0f);
    CHECK(area.player_pos.y == doctest::Approx(1.5f));

    // One-way 0x70 ledge: jumping down east (3, 4) -> (4, 4) succeeds, climbing back west is blocked.
    REQUIRE(enter_field(field, world, area, roster, grid, false, Vec2{3.5f, 4.5f}));
    CHECK(area.player_pos.y == doctest::Approx(3.0f));
    for (int i = 0; i < 15; ++i) {
        CHECK(step_field(field, world, area, roster, inventory, {HostInputDown | HostInputRight, 0}, 0.05f) ==
              FieldEvent::None);
    }
    CHECK(area.player_pos.x >= 4.0f);
    CHECK(area.player_pos.y == doctest::Approx(1.5f));
    for (int i = 0; i < 15; ++i) {
        CHECK(step_field(field, world, area, roster, inventory, {HostInputUp | HostInputLeft, 0}, 0.05f) ==
              FieldEvent::None);
    }
    CHECK(area.player_pos.x >= 4.0f);
    CHECK(area.player_pos.y == doctest::Approx(1.5f));

    // Camera orbit + position persist across enter_field(..., restore_position = true).
    const f32 before_yaw = field.camera.yaw_rad;
    CHECK(step_field(field, world, area, roster, inventory, {0, HostInputNext}, 0.05f) == FieldEvent::None);
    const f32 orbited_yaw = field.camera.yaw_rad;
    CHECK(orbited_yaw != doctest::Approx(before_yaw));
    const Vec3 saved_pos = area.player_pos;
    REQUIRE(enter_field(field, world, area, roster, grid, true));
    CHECK(area.player_pos == saved_pos);
    CHECK(field.camera.yaw_rad == doctest::Approx(orbited_yaw));
}

} // namespace
