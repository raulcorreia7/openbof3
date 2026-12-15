#include <bof3/field_worldmap.hpp>
#include <engine/sim/luau_host.hpp>

#include "../src/exploration.hpp"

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
        ModScriptSet{"bof3.vanilla_caps", {}, {}, {}, read_file_str(BOF3_VANILLA_CAPS_LUAU)}};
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

    AreaGridPayload grid;
    grid.area_id = "courtyard";
    grid.width = grid.height = 11;
    grid.tiles.assign(grid.width * grid.height, 0);
    for (u32 z = 0; z < grid.height; ++z) grid.tiles[z * grid.width + 9] = 1;
    grid.corners.resize(grid.tiles.size(), {16, 16, 16, 16});
    grid.grid.resize(grid.tiles.size(), 1);
    grid.atlas_width = 32;
    grid.atlas_height = 16;
    grid.atlas.resize(32 * 16 * 4, byte{255});
    REQUIRE(enter_field(field, world, area, roster, grid));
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

    grid.tiles.assign(grid.tiles.size(), 1);
    REQUIRE(enter_field(field, world, area, roster, grid));
    CHECK(field.preview);
    const Vec3 preview = area.player_pos;
    CHECK(step(HostInputRight, 0, 1.0f) == FieldEvent::None);
    CHECK(area.player_pos == preview);
    CHECK(step(0, HostInputConfirm, 0) == FieldEvent::Warp);
}

} // namespace
