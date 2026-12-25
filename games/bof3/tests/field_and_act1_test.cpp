#include <bof3/events.hpp>
#include <bof3/schema/content.hpp>
#include <bof3/systems/party.hpp>
#include <bof3/systems/stats.hpp>
#include <bof3/types.hpp>

#include "area/area_presenter.hpp"
#include "camera/orbit_camera.hpp"
#include "field/field_simulation.hpp"
#include "party/party_field.hpp"
#include "story/act1_scenes.hpp"
#include "story/scene_runner.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <doctest/doctest.h>
#include <vector>

namespace {

using namespace bof3;
using namespace core::literals;

sim::RenderImage MakeSolidImage(u32 width, u32 height, u8 r, u8 g, u8 b, u8 a = 255u) {
    sim::RenderImage img{};
    img.width = width;
    img.height = height;
    img.rgba.resize(usize{width} * usize{height} * 4u);
    for (usize i = 0u; i < img.rgba.size(); i += 4u) {
        img.rgba[i + 0u] = static_cast<byte>(r);
        img.rgba[i + 1u] = static_cast<byte>(g);
        img.rgba[i + 2u] = static_cast<byte>(b);
        img.rgba[i + 3u] = static_cast<byte>(a);
    }
    return img;
}

sim::PrototypeRecord MakeCharacterRecord(StrView category, StrView slug, StrView name, u32 index, f64 hp, f64 ap,
                                         f64 pwr, f64 def, f64 agl, f64 intel) {
    sim::PrototypeRecord rec{};
    rec.category = Str{category};
    rec.id = Str{slug};
    rec.strings["name"] = Str{name};
    rec.numbers["index"] = static_cast<f64>(index);
    rec.numbers["level"] = 1.0;
    rec.numbers["hp"] = hp;
    rec.numbers["ap"] = ap;
    rec.numbers["pwr"] = pwr;
    rec.numbers["def"] = def;
    rec.numbers["agl"] = agl;
    rec.numbers["intel"] = intel;
    rec.numbers["resistance_0"] = 2.0;
    return rec;
}

GameContent MakeSyntheticContent() {
    GameContent content{};
    content.catalog.Upsert(MakeCharacterRecord("character", "ryu", "Ryu", 0u, 70.0, 20.0, 12.0, 10.0, 8.0, 7.0));
    content.catalog.Upsert(MakeCharacterRecord("character", "nina", "Nina", 1u, 48.0, 34.0, 7.0, 7.0, 11.0, 12.0));
    content.catalog.Upsert(MakeCharacterRecord("character", "garr", "Garr", 2u, 110.0, 12.0, 18.0, 15.0, 5.0, 5.0));
    content.catalog.Upsert(MakeCharacterRecord("character", "teepo", "Teepo", 3u, 64.0, 24.0, 11.0, 8.0, 10.0, 9.0));
    content.catalog.Upsert(MakeCharacterRecord("character", "rei", "Rei", 4u, 60.0, 22.0, 10.0, 8.0, 14.0, 9.0));
    content.catalog.Upsert(MakeCharacterRecord("character", "momo", "Momo", 5u, 55.0, 30.0, 9.0, 9.0, 6.0, 14.0));
    content.catalog.Upsert(MakeCharacterRecord("character", "peco", "Peco", 6u, 80.0, 14.0, 13.0, 13.0, 6.0, 6.0));
    content.catalog.Upsert(
        MakeCharacterRecord("dragon_form", "whelp", "Whelp", 10u, 120.0, 40.0, 20.0, 16.0, 12.0, 12.0));
    for (u8 i = 0u; i < 8u; ++i) {
        content.sprites.push_back(MakeSolidImage(4u, 4u, static_cast<u8>(30u * i), 120u, 220u));
    }
    return content;
}

FieldMap MakeSyntheticArea() {
    FieldMap area{};
    area.area_id = "area024";
    area.display_name = "Dauna Mine";
    area.width = 10u;
    area.height = 10u;
    const usize cells = usize{area.width} * usize{area.height};
    area.tiles.assign(cells, 0u);
    area.cell_flags.assign(cells, CellFlags::None);
    area.grid.assign(cells, 1u);
    area.corner_heights.assign(cells, {0.0f, 0.0f, 0.0f, 0.0f});
    area.clear_color = {0.08f, 0.10f, 0.16f, 1.0f};
    area.atlas_width = 64u;
    area.atlas_height = 64u;
    area.atlas.assign(usize{64u} * usize{64u} * 4u, byte{200});
    area.tile_blend.assign(16u, 0u);
    area.tile_blend[2] = 0b011u; // semi-transparent additive tile slot 2.

    // Blocked wall at (4, 2).
    area.cell_flags[2u * area.width + 4u] = CellFlags::Blocked;
    // Split layer cells: even at (6, 2), odd at (7, 2).
    area.cell_flags[2u * area.width + 6u] = CellFlags::SplitLayer;
    area.cell_flags[2u * area.width + 7u] = CellFlags::SplitLayer | CellFlags::SplitLayerOdd;
    // Ladder at (8, 2) accepting facing North (1) only.
    area.cell_flags[2u * area.width + 8u] = CellFlags::Blocked | CellFlags::Ladder | LadderFacingFlag(1u);

    // Ramp at (2, 5) rising smoothly from 0.0 to 0.1.
    area.corner_heights[5u * area.width + 2u] = {0.0f, 0.1f, 0.0f, 0.1f};
    area.corner_heights[5u * area.width + 3u] = {0.1f, 0.1f, 0.1f, 0.1f};

    // High ledge cliff at (3, 7).
    area.cell_flags[7u * area.width + 3u] = CellFlags::Ledge;
    area.corner_heights[7u * area.width + 3u] = {0.8f, 0.8f, 0.8f, 0.8f};

    // Cell patch replacing (1, 1) with tile slot 2 when local flag (1, 5) is set.
    CellPatch patch{};
    patch.x = 1u;
    patch.y = 1u;
    patch.gate = FieldStory::LocalFlag(1u, 5u);
    patch.grid = 2u;
    area.cell_patches.push_back(patch);

    // 30 Hz animation remapping slot 1 -> slot 2 after step 1.
    TileAnimation anim{};
    anim.slot = 1u;
    anim.period = 4u;
    anim.frames = {{1u, 1u}, {3u, 2u}};
    anim.gate_kind = TileAnimGate::Always;
    anim.frame_rate_hz = 30.0f;
    area.animations.push_back(anim);

    // Wall quad geometry.
    MapQuad wall{};
    wall.vertices = {Vec3{0.0f, 0.0f, 0.0f}, Vec3{1.0f, 0.0f, 0.0f}, Vec3{0.0f, 1.0f, 0.0f}, Vec3{1.0f, 1.0f, 0.0f}};
    wall.texture = 2u;
    wall.gate = kDefaultMapGate;
    wall.semi_transparent = true;
    wall.abr = 1u;
    area.geometry.push_back(wall);

    // Model + model texture.
    area.model_textures.push_back(MakeSolidImage(4u, 4u, 255u, 180u, 80u));
    AreaModel model{};
    model.lit = true;
    AreaModelQuad mq{};
    mq.vertices = {Vec3{-0.5f, 0.0f, 0.0f}, Vec3{0.5f, 0.0f, 0.0f}, Vec3{-0.5f, 1.0f, 0.0f}, Vec3{0.5f, 1.0f, 0.0f}};
    mq.normal = {0.0f, 0.0f, 1.0f};
    mq.uv = {Vec2{0.0f, 0.0f}, Vec2{1.0f, 0.0f}, Vec2{0.0f, 1.0f}, Vec2{1.0f, 1.0f}};
    mq.texture = 0u;
    model.quads.push_back(mq);
    area.models.push_back(std::move(model));

    // Music zone covering entire area with encounters.
    MusicZone zone{};
    zone.start = {0.0f, 0.0f};
    zone.end = {10.0f, 10.0f};
    zone.music = 12u;
    zone.variations = {{FieldStory::LocalFlag(1u, 9u), 44u}};
    zone.encounter_rate = 16u;
    area.music_zones.push_back(zone);
    area.formations = {{1u, 2u}, {3u}};

    // Placements: NPC, Chest (with closed + opened images), Shop, Inn, Warp, Pushable rock, Model prop.
    Placement npc{};
    npc.id = 1u;
    npc.kind = PlacementKind::Actor;
    npc.position = {5.0f, 5.0f};
    npc.direction = PersonalActionRules::kFacingDown;
    npc.message_index = 0u;
    npc.blocks_walk = true;
    npc.image = MakeSolidImage(4u, 4u, 100u, 220u, 100u);
    area.placements.push_back(npc);

    Placement chest{};
    chest.id = 2u;
    chest.kind = PlacementKind::Chest;
    chest.position = {2.0f, 2.0f};
    chest.item_proto_id = 777u;
    chest.value = 150u;
    chest.blocks_walk = true;
    chest.image = MakeSolidImage(4u, 4u, 200u, 160u, 40u);
    chest.opened = MakeSolidImage(4u, 4u, 90u, 70u, 30u);
    area.placements.push_back(chest);

    Placement shop{};
    shop.id = 3u;
    shop.kind = PlacementKind::Shop;
    shop.position = {6.0f, 6.0f};
    shop.value = 3u;
    shop.blocks_walk = true;
    shop.image = MakeSolidImage(4u, 4u, 40u, 120u, 250u);
    area.placements.push_back(shop);

    Placement inn{};
    inn.id = 4u;
    inn.kind = PlacementKind::Inn;
    inn.position = {8.0f, 6.0f};
    inn.value = 25u;
    inn.blocks_walk = true;
    inn.image = MakeSolidImage(4u, 4u, 240u, 120u, 200u);
    area.placements.push_back(inn);

    Placement warp{};
    warp.id = 5u;
    warp.kind = PlacementKind::Warp;
    warp.position = {9.0f, 9.0f};
    warp.half_extent = {0.5f, 0.5f};
    warp.value = 5u;
    warp.destination = {3.0f, 4.0f};
    area.placements.push_back(warp);

    Placement rock{};
    rock.id = 6u;
    rock.kind = PlacementKind::Decoration;
    rock.position = {3.0f, 4.0f};
    rock.blocks_walk = true;
    rock.model_index = 0u;
    rock.image = MakeSolidImage(4u, 4u, 130u, 130u, 130u);
    area.placements.push_back(rock);

    return area;
}

struct MockRenderHost {
    std::vector<u64> uploaded_ids{};
    u32 upload_calls = 0u;
    bool has_camera = false;
    openbof::CameraView last_camera{};
    bool has_env = false;
    openbof::SceneEnvironment last_env{};
    std::vector<openbof::MeshDraw> meshes{};
    std::vector<openbof::SpriteDraw> sprites{};

    static bool UploadTexture(void* host, const openbof::TextureUpload* tex) {
        auto* self = static_cast<MockRenderHost*>(host);
        self->uploaded_ids.push_back(tex->id);
        ++self->upload_calls;
        return true;
    }

    static bool SetCamera(void* host, const openbof::CameraView* cam) {
        auto* self = static_cast<MockRenderHost*>(host);
        self->has_camera = true;
        self->last_camera = *cam;
        return true;
    }

    static bool SetEnvironment(void* host, const openbof::SceneEnvironment* env) {
        auto* self = static_cast<MockRenderHost*>(host);
        self->has_env = true;
        self->last_env = *env;
        return true;
    }

    static bool DrawMeshes(void* host, const openbof::MeshDraw* ptr, usize count) {
        auto* self = static_cast<MockRenderHost*>(host);
        self->meshes.assign(ptr, ptr + count);
        return true;
    }

    static bool DrawSprites(void* host, const openbof::SpriteDraw* ptr, usize count) {
        auto* self = static_cast<MockRenderHost*>(host);
        self->sprites.assign(ptr, ptr + count);
        return true;
    }

    openbof::RenderServiceTable table{
        openbof::kContractABIVersion,   static_cast<u32>(sizeof(openbof::RenderServiceTable)),
        &MockRenderHost::UploadTexture, nullptr,
        &MockRenderHost::SetCamera,     &MockRenderHost::SetEnvironment,
        &MockRenderHost::DrawMeshes,    &MockRenderHost::DrawSprites,
    };

    openbof::HostServiceTable MakeServices() noexcept {
        openbof::HostServiceTable svc{};
        svc.abi_version = openbof::kContractABIVersion;
        svc.struct_size = static_cast<u32>(sizeof(openbof::HostServiceTable));
        svc.capability_flags = openbof::kServiceCapRender;
        svc.host = this;
        svc.render = &table;
        return svc;
    }
};

} // namespace

TEST_CASE("Party spawns from PrototypeDb, trails in 3D, cycles leader, and triggers all 8 personal actions") {
    sim::SimWorld world;
    GameContent content = MakeSyntheticContent();
    FieldMap area = MakeSyntheticArea();
    GameContext ctx{};
    ctx.content = &content;

    const usize spawned = SpawnPartyFromCatalog(world, ctx, {1.0f, 0.0f, 1.0f});
    REQUIRE(spawned == 8u);
    REQUIRE(ctx.party.ActiveCount() == 3u);
    REQUIRE(ctx.party.ReserveCount() == 5u);
    REQUIRE(ctx.leader != entt::null);

    const auto* ryu_id = world.Registry().try_get<CharacterIdentity>(ctx.leader);
    REQUIRE(ryu_id != nullptr);
    CHECK(ryu_id->character_id == 0u);
    CHECK(ryu_id->slug == "ryu"_id);
    CHECK(world.Registry().get<systems::BaseAttributes>(ctx.leader).max_hp == 70);

    // Move leader along a trail and update followers.
    auto& trail = world.Registry().get<PartyTrail>(ctx.leader);
    auto& leader_tr = world.Registry().get<Transform3D>(ctx.leader);
    for (u32 step = 1u; step <= 12u; ++step) {
        leader_tr.position = {1.0f + static_cast<f32>(step) * 0.25f, 0.0f, 1.0f};
        trail.Push(leader_tr.position);
        UpdatePartyFollowers(world, ctx, &area, 0.05);
    }
    const entt::entity follower = ctx.party.active_members[1];
    const auto& follower_tr = world.Registry().get<Transform3D>(follower);
    CHECK(follower_tr.position.x > 1.0f);
    CHECK(follower_tr.position.x < leader_tr.position.x);

    // Cycle leader across all 3 active members and back.
    const entt::entity second = CyclePartyLeader(world, ctx, 1);
    CHECK(second != ctx.party.active_members[0]);
    CHECK(world.Registry().all_of<LeaderTag>(second));
    CHECK(world.Registry().all_of<FollowerTag>(ctx.party.active_members[0]));
    const entt::entity third = CyclePartyLeader(world, ctx, 1);
    CHECK(third != second);
    const entt::entity back = CyclePartyLeader(world, ctx, 1);
    CHECK(back == ctx.party.active_members[0]);

    // Exercise all 8 personal actions across every canonical member entity.
    u32 interactions = 0u;
    const auto sub =
        world.EventsBus().Subscribe<InteractionTriggered>([&](const InteractionTriggered&) { ++interactions; });
    (void)sub;

    std::vector<entt::entity> everyone;
    for (const entt::entity e : ctx.party.active_members) everyone.push_back(e);
    for (const entt::entity e : ctx.party.reserve_members) everyone.push_back(e);
    REQUIRE(everyone.size() == 8u);

    const entt::entity rock = world.Registry().create();
    world.Registry().emplace<Transform3D>(rock, Transform3D{{leader_tr.position.x, 0.0f, leader_tr.position.z + 1.0f}});
    world.Registry().emplace<PropTag>(rock);

    for (const entt::entity member : everyone) {
        ctx.leader = member;
        world.Registry().emplace_or_replace<Transform3D>(member, Transform3D{leader_tr.position});
        world.Registry().emplace_or_replace<Facing>(member, Facing{PersonalActionRules::kFacingDown, true});
        const auto outcome = PerformPersonalAction(world, ctx, &area, 0xF4u);
        CHECK(outcome.triggered);
        CHECK_FALSE(outcome.action_id.empty());
        if (outcome.form == CharacterForm::Garr) CHECK(outcome.pushed_block);
        if (outcome.form == CharacterForm::Rei) CHECK(outcome.unlocked_lock);
        if (outcome.form == CharacterForm::Momo) CHECK(outcome.projectile_fired);
        if (outcome.form == CharacterForm::NinaChild) CHECK(outcome.airborne);
        if (outcome.form == CharacterForm::Teepo || outcome.form == CharacterForm::Peco) {
            CHECK(outcome.kick_kind == PersonalActionRules::KickCellKind::Debris);
        }
    }
    world.EventsBus().Flush();
    CHECK(interactions == 8u);
}

TEST_CASE("OrbitCamera keeps exact integer 90-degree yaw stepping, easing, presets, cut_epoch, and Hor+") {
    OrbitCamera cam{};
    cam.Reset(0, {2.0f, 0.0f, 3.0f});
    const u64 initial_epoch = cam.CutEpoch();
    CHECK(cam.TargetYawDegrees() == 0);

    cam.Update(1.0 / 60.0, openbof::kInputNext, {2.0f, 0.0f, 3.0f});
    CHECK(cam.TargetYawDegrees() == 90);
    CHECK(cam.CurrentYawDegrees() > 0.0f);
    CHECK(cam.CurrentYawDegrees() < 90.0f);

    for (u32 i = 0u; i < 60u; ++i) cam.Update(1.0 / 60.0, 0u, {2.0f, 0.0f, 3.0f});
    CHECK(cam.CurrentYawDegrees() == doctest::Approx(90.0f).epsilon(0.1f));

    cam.StepNext();
    CHECK(cam.TargetYawDegrees() == 180);
    cam.StepNext();
    CHECK(cam.TargetYawDegrees() == 270);
    cam.StepNext();
    CHECK(cam.TargetYawDegrees() == 0);
    cam.StepPrevious();
    CHECK(cam.TargetYawDegrees() == 270);

    cam.SetPreset(CameraPreset::Wide, false);
    CHECK(cam.Preset() == CameraPreset::Wide);
    cam.SnapCut({5.0f, 0.5f, 6.0f});
    CHECK(cam.CutEpoch() == initial_epoch + 1u);
    CHECK(cam.CurrentYawDegrees() == doctest::Approx(270.0f));
    CHECK(cam.Distance() == doctest::Approx(48.0f));

    const openbof::CameraView exported = cam.ToCameraView(true);
    CHECK(exported.allow_widescreen);
    CHECK(exported.cut_epoch == cam.CutEpoch());
}

TEST_CASE("Field simulation handles walkmesh, ladders, chests, NPCs, shops, inns, portals, music, and encounters") {
    sim::SimWorld world;
    GameContent content = MakeSyntheticContent();
    FieldMap area = MakeSyntheticArea();
    GameContext ctx{};
    ctx.content = &content;
    ctx.session.config.encounter_rate_scale = 2.0f;

    (void)SpawnPartyFromCatalog(world, ctx, {1.5f, 0.0f, 1.5f});
    FieldState state{};
    const usize entity_count = SpawnAreaEntities(world, state, area, ctx.session.story, 24u);
    CHECK(entity_count == 6u);

    OrbitCamera cam{};
    cam.Reset(0, {1.5f, 0.0f, 1.5f});

    // Walkmesh checks: blocked wall, split layer mismatch, ladder facing gate, height interpolation, ledge rise.
    bool on_ladder = false;
    CHECK_FALSE(CanStepWalkmesh(area, {3.5f, 2.5f}, {4.5f, 2.5f}, 3u, on_ladder));
    CHECK_FALSE(CanStepWalkmesh(area, {6.5f, 2.5f}, {7.5f, 2.5f}, 3u, on_ladder));
    CHECK_FALSE(CanStepWalkmesh(area, {8.5f, 3.5f}, {8.5f, 2.5f}, 5u, on_ladder));
    CHECK(CanStepWalkmesh(area, {8.5f, 3.5f}, {8.5f, 2.5f}, 1u, on_ladder));
    CHECK(on_ladder);
    CHECK_FALSE(CanStepWalkmesh(area, {2.5f, 7.5f}, {3.5f, 7.5f}, 3u, on_ladder));
    CHECK(SampleTerrainHeight(area.width, area.height, area.corner_heights, {2.2f, 5.2f}) == doctest::Approx(0.05f));

    // Subscribe to domain events.
    u32 chests_opened = 0u;
    u32 portals = 0u;
    u32 areas_requested = 0u;
    u32 battles = 0u;
    u32 shops = 0u;
    u32 inns = 0u;
    u32 dialogues = 0u;
    const auto s1 = world.EventsBus().Subscribe<ChestOpened>([&](const ChestOpened& ev) {
        ++chests_opened;
        CHECK(ev.chest_id == 2u);
        CHECK(ev.item_proto_id == 777u);
        CHECK(ev.money == 150u);
    });
    const auto s2 = world.EventsBus().Subscribe<PortalEntered>([&](const PortalEntered& ev) {
        ++portals;
        CHECK(ev.target_area == 5u);
    });
    const auto s3 = world.EventsBus().Subscribe<AreaRequested>([&](const AreaRequested&) { ++areas_requested; });
    const auto s4 = world.EventsBus().Subscribe<BattleStarted>([&](const BattleStarted&) { ++battles; });
    const auto s5 = world.EventsBus().Subscribe<ShopOpened>([&](const ShopOpened&) { ++shops; });
    const auto s6 = world.EventsBus().Subscribe<InnRested>([&](const InnRested&) { ++inns; });
    const auto s7 = world.EventsBus().Subscribe<DialogueStarted>([&](const DialogueStarted&) { ++dialogues; });
    (void)s1;
    (void)s2;
    (void)s3;
    (void)s4;
    (void)s5;
    (void)s6;
    (void)s7;

    // Open chest at (2, 2).
    auto& leader_tr = world.Registry().get<Transform3D>(ctx.leader);
    auto& leader_facing = world.Registry().get<Facing>(ctx.leader);
    leader_tr.position = {1.2f, 0.0f, 2.0f};
    leader_facing = {PersonalActionRules::kFacingRight, false};
    ctx.input = {0u, openbof::kInputConfirm, 0u, 0.0f, 0.0f, 1280u, 720u};
    const auto chest_res = StepField(world, ctx, cam, state, area, 1.0 / 60.0);
    world.EventsBus().Flush();
    CHECK(chest_res.opened_chest);
    CHECK(chests_opened == 1u);
    CHECK(ctx.inventory.currency == 150);

    // Talk to NPC at (5, 5), shop at (6, 6), inn at (8, 6).
    const auto interact_at = [&](Vec3 pos, u8 dir) {
        state.interact_cooldown_ticks = 0u;
        leader_tr.position = pos;
        leader_facing = {dir, false};
        ctx.input = {0u, openbof::kInputConfirm, 0u, 0.0f, 0.0f, 1280u, 720u};
        (void)StepField(world, ctx, cam, state, area, 1.0 / 60.0);
        world.EventsBus().Flush();
    };
    interact_at({4.2f, 0.0f, 5.0f}, PersonalActionRules::kFacingRight);
    interact_at({5.2f, 0.0f, 6.0f}, PersonalActionRules::kFacingRight);
    interact_at({7.2f, 0.0f, 6.0f}, PersonalActionRules::kFacingRight);
    CHECK(dialogues == 1u);
    CHECK(shops == 1u);
    CHECK(inns == 1u);

    // Move right using dash / autorun until random encounter trips and music zone updates.
    ctx.session.config.autorun = true;
    leader_tr.position = {1.0f, 0.0f, 4.0f};
    state.encounter_pending = false;
    state.encounter_threshold = 2.0f;
    for (u32 i = 0u; i < 40u && battles == 0u; ++i) {
        leader_tr.position = {1.0f, 0.0f, 4.0f};
        ctx.input = {openbof::kInputRight, 0u, 0u, 0.0f, 0.0f, 1280u, 720u};
        const auto res = StepField(world, ctx, cam, state, area, 0.1);
        CHECK(res.dashed);
        world.EventsBus().Flush();
    }
    CHECK(state.active_music_track == 12u);
    CHECK(battles == 1u);

    // Music zone variation reacts to FieldStory flag.
    ctx.session.story.conditions.push_back(FieldStory::LocalFlag(1u, 9u));
    ctx.input = {0u, 0u, 0u, 0.0f, 0.0f, 1280u, 720u};
    const auto var_res = StepField(world, ctx, cam, state, area, 0.016);
    CHECK(var_res.music_changed);
    CHECK(state.active_music_track == 44u);

    // Pushable rock at (3, 4) moves when walking into it.
    leader_tr.position = {2.35f, 0.0f, 4.0f};
    state.push_cooldown_ticks = 0u;
    ctx.input = {openbof::kInputRight, 0u, 0u, 0.0f, 0.0f, 1280u, 720u};
    const auto push_res = StepField(world, ctx, cam, state, area, 0.05);
    CHECK(push_res.pushed_block);

    // Portal at (9, 9) emits PortalEntered + AreaRequested.
    state.portal_cooldown_ticks = 0u;
    leader_tr.position = {9.0f, 0.0f, 9.0f};
    ctx.input = {0u, 0u, 0u, 0.0f, 0.0f, 1280u, 720u};
    const auto portal_res = StepField(world, ctx, cam, state, area, 0.016);
    world.EventsBus().Flush();
    CHECK(portal_res.portal_entered);
    CHECK(portals == 1u);
    CHECK(areas_requested == 1u);
}

TEST_CASE("AreaPresenter caches texture uploads, emits patched/animated terrain meshes, and depth-sorts billboards") {
    sim::SimWorld world;
    GameContent content = MakeSyntheticContent();
    FieldMap area = MakeSyntheticArea();
    GameContext ctx{};
    ctx.content = &content;

    (void)SpawnPartyFromCatalog(world, ctx, {2.0f, 0.0f, 2.0f});
    FieldState state{};
    (void)SpawnAreaEntities(world, state, area, ctx.session.story, 24u);

    OrbitCamera cam{};
    cam.Reset(0, {5.0f, 0.0f, 5.0f});
    MockRenderHost host{};
    const openbof::HostServiceTable svc = host.MakeServices();

    AreaPresenter presenter{};
    PresentOptions opts{};
    opts.content_revision = 1u;
    opts.sim_seconds = 0.0;
    opts.interior = true;
    opts.weather_kind = 2u;
    opts.weather_intensity = 0.9f;
    opts.allow_widescreen = true;

    const PresentStats first = presenter.Present(&svc, world, &content, area, 24u, cam, ctx.session.story, opts);
    CHECK(first.mesh_count >= 2u);
    CHECK(first.terrain_quads > 0u);
    CHECK(first.model_quads > 0u);
    CHECK(first.sprite_count >= 6u); // 3 party + NPC + chest + shop + inn + rock
    CHECK(first.active_animations == 1u);
    CHECK(first.textures_uploaded > 0u);
    REQUIRE(host.has_camera);
    CHECK(host.last_camera.allow_widescreen);
    REQUIRE(host.has_env);
    CHECK(host.last_env.interior);
    CHECK(host.last_env.weather_intensity == doctest::Approx(0.0f));
    CHECK(host.last_env.widescreen_mode == 1u);

    // Every billboard sprite must be world-space with ground-pivot {0.5, 1.0}.
    for (const auto& sp : host.sprites) {
        CHECK(sp.world_space);
        CHECK(sp.pivot.x == doctest::Approx(0.5f));
        CHECK(sp.pivot.y == doctest::Approx(1.0f));
    }

    // Verify back-to-front depth sorting (farther Z from camera eye at +Z appears earlier).
    for (usize i = 1u; i < host.sprites.size(); ++i) {
        CHECK(host.sprites[i - 1u].position.z <= host.sprites[i].position.z + 0.001f);
    }

    // Second frame with identical revision produces zero redundant texture uploads.
    const u32 uploads_after_first = host.upload_calls;
    const PresentStats second = presenter.Present(&svc, world, &content, area, 24u, cam, ctx.session.story, opts);
    CHECK(host.upload_calls == uploads_after_first);
    CHECK(second.textures_uploaded == 0u);
    CHECK(second.cache_hits > 0u);

    // Bumping revision triggers a re-upload.
    opts.content_revision = 2u;
    const PresentStats third = presenter.Present(&svc, world, &content, area, 24u, cam, ctx.session.story, opts);
    CHECK(third.textures_uploaded > 0u);
}

TEST_CASE("Act 1 SCENA00 and SCENA01 SceneGraphs progress cleanly from Dauna breakout through McNeil") {
    for (const SceneGraph* graph : AllAct1Scenes()) {
        REQUIRE(graph != nullptr);
        CHECK(graph->Validate());
    }
    CHECK(FindAct1Scene("scena00.dauna_mine_whelp"_id) == &DaunaMineWhelpScene());
    CHECK(FindAct1Scene("scena01.cedar_woods_cabin"_id) == &CedarWoodsCabinScene());
    CHECK(FindAct1Scene("scena01.mcneil_and_plate"_id) == &CedarMcNeilArcScene());

    sim::SimWorld world;
    GameContext ctx{};
    OrbitCamera cam{};
    SceneRunner runner{};

    // SCENA00: Dauna Mine whelp -> Gary & Mogu -> worker escape -> train capture -> cage escape.
    REQUIRE(runner.Start(&DaunaMineWhelpScene(), world, ctx, &cam));
    CHECK(runner.WaitingFor() == SceneWaitKind::AreaLoad);
    runner.NotifyAreaLoaded(kAreaDaunaMineWhelp);
    (void)runner.Tick(0.016, world, ctx, &cam);
    CHECK(runner.WaitingFor() == SceneWaitKind::Dialogue);
    runner.AdvanceDialogue();
    (void)runner.Tick(0.016, world, ctx, &cam);
    (void)runner.Tick(0.6, world, ctx, &cam);            // fade out
    (void)runner.Tick(0.6, world, ctx, &cam);            // fade in
    CHECK(runner.WaitingFor() == SceneWaitKind::Battle); // Gary & Mogu
    runner.NotifyBattleWon();
    (void)runner.Tick(0.016, world, ctx, &cam);
    CHECK(runner.WaitingFor() == SceneWaitKind::AreaLoad);
    runner.NotifyAreaLoaded(kAreaDaunaMineWorker);
    (void)runner.Tick(0.016, world, ctx, &cam);
    CHECK(runner.WaitingFor() == SceneWaitKind::Battle); // Miners
    runner.NotifyBattleWon();
    (void)runner.Tick(0.016, world, ctx, &cam);
    CHECK(runner.WaitingFor() == SceneWaitKind::Dialogue); // Foreman capture line
    runner.AdvanceDialogue();
    (void)runner.Tick(0.016, world, ctx, &cam);
    CHECK(runner.WaitingFor() == SceneWaitKind::AreaLoad);
    runner.NotifyAreaLoaded(kAreaTitleIntroTrain);
    (void)runner.Tick(0.016, world, ctx, &cam);
    CHECK(runner.WaitingFor() == SceneWaitKind::CageEscape);
    for (u32 tap = 0u; tap < 35u && runner.WaitingFor() == SceneWaitKind::CageEscape; ++tap) {
        runner.FeedCageInput({.frame = tap, .right = (tap % 2u == 1u), .left = (tap % 2u == 0u)});
    }
    (void)runner.Tick(0.016, world, ctx, &cam);
    (void)runner.Tick(0.6, world, ctx, &cam); // fade to Cedar Woods
    CHECK(runner.Finished());
    CHECK(ctx.session.story.Test(FieldStory::LocalFlag(0u, 1u), 0u, 0u));
    CHECK(ctx.session.story.Test(FieldStory::LocalFlag(0u, 7u), 0u, 0u));

    // SCENA01 part 1: Cedar Woods cabin wake.
    REQUIRE(runner.Start(&CedarWoodsCabinScene(), world, ctx, &cam));
    runner.NotifyAreaLoaded(kAreaCedarWoodsRyuFound);
    (void)runner.Tick(0.016, world, ctx, &cam);
    runner.AdvanceDialogue();
    (void)runner.Tick(0.016, world, ctx, &cam);
    runner.NotifyAreaLoaded(kAreaCedarWoodsHouse);
    (void)runner.Tick(0.016, world, ctx, &cam);
    (void)runner.Tick(0.5, world, ctx, &cam);
    (void)runner.Tick(0.5, world, ctx, &cam);
    CHECK(runner.WaitingFor() == SceneWaitKind::Dialogue);
    runner.AdvanceDialogue();
    (void)runner.Tick(0.016, world, ctx, &cam);
    CHECK(runner.Finished());
    CHECK(ctx.session.mode == GameMode::Field);
    CHECK(ctx.session.story.Test(FieldStory::LocalFlag(1u, 16u), 1u, 0u));

    // Verify domain scene adapters (WhelpScene / CedarScene) are wired cleanly.
    const auto whelp_fx = runner.AdvanceWhelpBeat({}, false);
    CHECK(whelp_fx.action == whelp_scene::Action::Begin);
    const auto cedar_cue = runner.AdvanceCedarBeat({.stage = cedar_scene::Stage::EnterWoods});
    CHECK(cedar_cue.kind == cedar_scene::Cue::Begin);

    // Verify dynamic dialogue text resolution from GameContent (zero hardcoded prose in C++).
    GameContent dialogue_content{};
    dialogue_content.areas.resize(kAreaCedarWoodsBunyanBeforeNue + 1u);
    dialogue_content.areas[kAreaCedarWoodsBunyanBeforeNue].messages.resize(9u);
    dialogue_content.areas[kAreaCedarWoodsBunyanBeforeNue].messages[7] = "SYNTH_LOCKED_MSG";
    dialogue_content.areas[kAreaCedarWoodsBunyanBeforeNue].messages[8] = "SYNTH_PICK_MSG";
    ctx.content = &dialogue_content;

    // SCENA01 part 2: Bunyan's hut rejects non-Rei leader, succeeds with Rei, continues through Nue & McNeil.
    ctx.session.story.leader = 0u; // Ryu
    REQUIRE(runner.Start(&CedarMcNeilArcScene(), world, ctx, &cam));
    runner.NotifyAreaLoaded(kAreaCedarWoodsBunyanBeforeNue);
    const auto locked_report = runner.Tick(0.016, world, ctx, &cam);
    CHECK(locked_report.current_node == 2u);
    CHECK(locked_report.active_label == "hut_locked_prompt"_id);
    CHECK(locked_report.resolved_text == "SYNTH_LOCKED_MSG");

    ctx.session.story.leader = 4u; // Rei
    runner.AdvanceDialogue();
    const auto pick_report = runner.Tick(0.016, world, ctx, &cam);
    CHECK(pick_report.current_node == 3u);
    CHECK(pick_report.resolved_text == "SYNTH_PICK_MSG");
    runner.AdvanceDialogue();
    (void)runner.Tick(0.016, world, ctx, &cam);
    runner.NotifyAreaLoaded(kAreaMcNeilBeforeNue);
    (void)runner.Tick(0.016, world, ctx, &cam);
    runner.AdvanceDialogue();
    (void)runner.Tick(0.016, world, ctx, &cam);
    runner.NotifyAreaLoaded(kAreaMountGlaus);
    (void)runner.Tick(0.016, world, ctx, &cam);
    runner.NotifyAreaLoaded(kAreaNueCave);
    (void)runner.Tick(0.016, world, ctx, &cam);
    runner.NotifyBattleWon();
    (void)runner.Tick(0.016, world, ctx, &cam);
    runner.NotifyAreaLoaded(kAreaMcNeil);
    (void)runner.Tick(0.016, world, ctx, &cam);
    runner.NotifyAreaLoaded(kAreaFarm);
    (void)runner.Tick(0.016, world, ctx, &cam);
    runner.NotifyAreaLoaded(kAreaMcNeilManorArea);
    (void)runner.Tick(0.016, world, ctx, &cam);
    CHECK(runner.Finished());
    CHECK(ctx.session.story.Test(FieldStory::LocalFlag(1u, 4u), 1u, 0u));
    CHECK(ctx.session.story.Test(FieldStory::LocalFlag(1u, 58u), 1u, 0u));
}
