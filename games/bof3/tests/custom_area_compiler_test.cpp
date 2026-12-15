#include "../src/custom_area_compiler.hpp"
#include "../src/field.hpp"
#include "../src/mod_menu.hpp"
#include "../src/session.hpp"

#include <cmath>
#include <doctest/doctest.h>

using namespace bof3;

namespace {

GameContent make_minimal_retail_content() {
    GameContent content{};
    // Provide a minimal retail area002 with a valid 32x32 atlas and tile grid (zero synthetic game art in compiler).
    FieldMap mine{};
    mine.area_id = "area002";
    mine.width = 40;
    mine.height = 32;
    mine.atlas_width = 64;
    mine.atlas_height = 64;
    mine.atlas.assign(static_cast<usize>(mine.atlas_width) * mine.atlas_height * 4u, byte{0xff});
    mine.tiles.assign(static_cast<usize>(mine.width) * mine.height, 0u);
    mine.grid.assign(static_cast<usize>(mine.width) * mine.height, 1u);
    mine.grid[28u * mine.width + 38u] = 2u;
    mine.grid[29u * mine.width + 38u] = 3u;
    mine.geometry.push_back({{Vec3{0, 1, 0}, Vec3{1, 1, 0}, Vec3{0, 0, 0}, Vec3{1, 0, 0}}, 4u});
    content.areas.push_back(std::move(mine));

    // Provide area000 with retail Shop/Inn sprites and area103 with retail Chest sprite.
    FieldMap town{};
    town.area_id = "area000";
    town.width = 8;
    town.height = 8;
    town.tiles.assign(64, 0u);
    Placement shop{};
    shop.kind = PlacementKind::Shop;
    shop.image = {0, 0, 0, 0, 16, 16, std::vector<byte>(16u * 16u * 4u, byte{0xaa}), 0, {}};
    town.placements.push_back(shop);
    Placement inn{};
    inn.kind = PlacementKind::Inn;
    inn.image = {0, 0, 0, 0, 16, 16, std::vector<byte>(16u * 16u * 4u, byte{0xbb}), 0, {}};
    town.placements.push_back(inn);
    content.areas.push_back(std::move(town));

    FieldMap chest_room{};
    chest_room.area_id = "area103";
    chest_room.width = 8;
    chest_room.height = 8;
    chest_room.tiles.assign(64, 0u);
    Placement chest{};
    chest.kind = PlacementKind::Chest;
    chest.image = {0, 0, 0, 0, 16, 16, std::vector<byte>(16u * 16u * 4u, byte{0xcc}), 0, {}};
    chest.opened = {0, 0, 0, 0, 16, 16, std::vector<byte>(16u * 16u * 4u, byte{0xdd}), 0, {}};
    chest_room.placements.push_back(chest);
    content.areas.push_back(std::move(chest_room));
    return content;
}

FieldEvent interact_at(Exploration& field, Session& session, Vec2 stand_pos, Vec3 face_dir) {
    session.area.player_pos = {
        stand_pos.x, sample_terrain_height(field.map.width, field.map.height, field.data->corner_heights, stand_pos),
        stand_pos.y};
    field.facing = face_dir;
    engine::sim::InputSnapshot snap{};
    snap.pressed_mask = engine::sim::HostInputConfirm;
    return step_field(field, session.world, session.area, session.roster, session.inventory, snap, 1.0f / 60.0f,
                      &session.items, session.story, &session.dispatch);
}

} // namespace

TEST_CASE("bof3 custom_area_compiler loads mods/dev-gym and exercises traversal, triggers, stations, and portals") {
    Session session;
    ModMenu mods(session.world);
    REQUIRE(mods.load(DEV_GYM_MOD_DIR, ""));

    const GameContent content = make_minimal_retail_content();
    auto compiled = compile_custom_areas(mods.host().prototypes(), content);
    REQUIRE(compiled.has_value());
    REQUIRE(compiled->size() == 1u);

    const FieldMap& gym = compiled->front();
    CHECK(gym.area_id == "dev-gym");
    CHECK(gym.is_mod_area);
    CHECK(gym.safe_zone);
    CHECK(gym.all_items_shop);
    CHECK(gym.width == 32u);
    CHECK(gym.height == 28u);
    CHECK(gym.atlas_width == 64u);
    CHECK(!gym.geometry.empty());
    CHECK(gym.mod_triggers.size() == 1u);

    // Verify all 20 SCENA00..SCENA19 chapter portals are registered.
    usize chapter_portals = 0;
    for (const Placement& p : gym.placements) {
        if (p.kind == PlacementKind::ChapterPortal) ++chapter_portals;
    }
    CHECK(chapter_portals == 20u);

    // Create party leader and enter dev-gym.
    const auto ryu = session.world.registry().create();
    session.world.registry().emplace<MemberName>(ryu, "Ryu");
    session.world.registry().emplace<ActorStats>(ryu);
    session.world.registry().emplace<engine::sim::Transform>(ryu);
    party_add_member(session.world, session.roster, ryu);

    Exploration field;
    REQUIRE(enter_field(field, session.world, session.area, session.roster, gym));
    CHECK(session.area.area_id == "dev-gym");
    CHECK(session.area.player_pos.x == doctest::Approx(16.5f));
    CHECK(session.area.player_pos.z == doctest::Approx(14.5f));

    // 1. Climb 0xB3 ladder from lower floor (8.5, 12.5) West across (7, 12) up to terrace (6.5, 12.5) at y=0.75.
    session.area.player_pos = {8.1f, 0.0f, 12.5f};
    field.camera.yaw_rad = 0.0f;
    // With yaw=0, move_axis maps Up+Left / pure world step; drive with move_x/move_y by setting yaw so Left = -X.
    // Even simpler: compute exact yaw where Right = (+1, 0) and Down = (0, +1): down_axis needs (0, +1)?
    // Let's check: down_axis = {copysign(d, -sin(yaw)), copysign(d, -cos(yaw))} -> always 45 deg diagonal!
    // So moving pure West (-X) with yaw = -3*pi/4: down = (+d, +d), right = (+d, -d).
    // (-X) = (-0.707, +0.707) -> left + up! Let's step diagonally with HostInputUp | HostInputLeft!
    field.camera.yaw_rad = -std::numbers::pi_v<f32> * 0.75f;
    bool climbed = false;
    for (int i = 0; i < 60; ++i) {
        engine::sim::InputSnapshot in{};
        in.held_mask = engine::sim::HostInputUp | engine::sim::HostInputLeft;
        (void)step_field(field, session.world, session.area, session.roster, session.inventory, in, 1.0f / 60.0f);
        if (field.ladder.active) climbed = true;
        if (session.area.player_pos.x < 7.0f && !field.ladder.active) break;
    }
    CHECK(climbed);
    CHECK(session.area.player_pos.x < 7.0f);
    CHECK(session.area.player_pos.y == doctest::Approx(0.75f));

    // 2. Step onto the High Terrace spatial trigger (4..6, 11..13) and verify Luau Stage 2 event + mod save update.
    for (int i = 0; i < 40; ++i) {
        engine::sim::InputSnapshot in{};
        in.held_mask = engine::sim::HostInputUp | engine::sim::HostInputLeft;
        (void)step_field(field, session.world, session.area, session.roster, session.inventory, in, 1.0f / 60.0f);
        session.world.tick(1.0 / 60.0);
        if (session.area.player_pos.x < 5.5f) break;
    }
    CHECK(field.message.contains("High Terrace"));
    const auto telemetry = mods.host().activate_option("bof3.dev_gym", "telemetry", 0);
    REQUIRE(telemetry.has_value());
    CHECK(telemetry->contains("Terrace visits: 1"));

    // 3. Step North across 0x70 one-way ledge (4.5, 10.2) -> (4.5, 9.5): drops from 0.75 to 0.0!
    // With yaw = -3*pi/4: North (-Z) is HostInputUp | HostInputRight!
    session.area.player_pos = {4.5f, 0.75f, 10.2f};
    for (int i = 0; i < 20; ++i) {
        engine::sim::InputSnapshot in{};
        in.held_mask = engine::sim::HostInputUp | engine::sim::HostInputRight;
        (void)step_field(field, session.world, session.area, session.roster, session.inventory, in, 1.0f / 60.0f);
    }
    CHECK(session.area.player_pos.z < 10.0f);
    CHECK(session.area.player_pos.y == doctest::Approx(0.0f));

    // 4. Attempting to walk South (+Z = HostInputDown | HostInputLeft) back UP the 0x70 ledge MUST be blocked!
    for (int i = 0; i < 20; ++i) {
        engine::sim::InputSnapshot in{};
        in.held_mask = engine::sim::HostInputDown | engine::sim::HostInputLeft;
        (void)step_field(field, session.world, session.area, session.roster, session.inventory, in, 1.0f / 60.0f);
    }
    CHECK(session.area.player_pos.z < 10.0f);
    CHECK(session.area.player_pos.y == doctest::Approx(0.0f));

    // 5. Walk UP the 5-step staircase (3.5, 21.2 -> 3.5, 15.2): reaches height 0.75 smoothly!
    session.area.player_pos = {3.5f, 0.0f, 21.2f};
    for (int i = 0; i < 160; ++i) {
        engine::sim::InputSnapshot in{};
        in.held_mask = engine::sim::HostInputUp | engine::sim::HostInputRight;
        (void)step_field(field, session.world, session.area, session.roster, session.inventory, in, 1.0f / 60.0f);
        if (session.area.player_pos.z < 15.3f) break;
    }
    CHECK(session.area.player_pos.z < 15.5f);
    CHECK(session.area.player_pos.y == doctest::Approx(0.75f));

    // 6. Interact with Chest, PartyStation, BattleSpawner, Wildcard BossSpawner, Shop, Inn, Master, Skills,
    // ActivityPortal, Retail Portal, ChapterPortal!
    const i64 zenny_before = session.inventory.zenny;
    CHECK(interact_at(field, session, {18.6f, 14.5f}, {1, 0, 0}) == FieldEvent::None);
    CHECK(session.inventory.zenny == zenny_before + 5000);

    CHECK(interact_at(field, session, {20.6f, 12.5f}, {1, 0, 0}) == FieldEvent::PartyStation);
    CHECK(interact_at(field, session, {23.6f, 12.5f}, {1, 0, 0}) == FieldEvent::BattleSpawner);
    CHECK(field.spawner_mode == "enemy_picker");

    CHECK(interact_at(field, session, {26.6f, 12.5f}, {1, 0, 0}) == FieldEvent::BossSpawner);
    CHECK(field.spawner_mode == "wildcard_boss");

    CHECK(interact_at(field, session, {20.6f, 16.5f}, {1, 0, 0}) == FieldEvent::Shop);
    CHECK(interact_at(field, session, {23.6f, 16.5f}, {1, 0, 0}) == FieldEvent::Inn);
    CHECK(interact_at(field, session, {20.6f, 19.5f}, {1, 0, 0}) == FieldEvent::Master);
    CHECK(interact_at(field, session, {23.6f, 19.5f}, {1, 0, 0}) == FieldEvent::Skills);

    CHECK(interact_at(field, session, {11.5f, 23.6f}, {0, 0, 1}) == FieldEvent::ActivityPortal);
    CHECK(field.target_activity == "fishing");

    CHECK(interact_at(field, session, {16.5f, 7.8f}, {0, 0, -1}) == FieldEvent::Warp);
    CHECK(field.destination == "area000");

    CHECK(interact_at(field, session, {3.5f, 2.8f}, {0, 0, -1}) == FieldEvent::ChapterPortal);
    CHECK(field.target_chapter == Opt<u32>{0u});
}
