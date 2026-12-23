#include <bof3/domain/scenario/desert_lift.hpp>
#include <bof3/domain/scenario/dragnier_surface.hpp>
#include <bof3/domain/scenario/mine_dragon.hpp>
#include <bof3/domain/scenario/momo_tower.hpp>
#include <bof3/domain/scenario/ogre_road.hpp>
#include <bof3/domain/scenario/parch_shisu.hpp>
#include <bof3/domain/scenario/shisu_voyage.hpp>

#include "../fixtures/scenario_host_fixture.hpp"

#include <doctest/doctest.h>

namespace {

using namespace bof3;
using namespace bof3::domain::scenario;

using Act3Fake = bof3::test_fixtures::ScenarioHostFixture;

Act3Fake MakeAct3Fake() noexcept {
    Act3Fake fake{};
    fake.lead_id = kCharRyuAdult;
    fake.free_slot = 3u;
    return fake;
}

TEST_CASE("bof3_domain boat voyage, arrival, and parch shisu handle transitions") {
    Act3Fake bt = MakeAct3Fake();
    Host bh = bt.AsHost();
    shisu_voyage::BoatOps bops{
        .lead_facing = [](void*) -> u8 { return kFacingLeft; },
        .reset_camera_offset_y = [](void*) {},
        .camera_moving = [](void*) -> u8 { return 0u; },
    };
    shisu_voyage::StepBoatVoyage(bh, bops);
    CHECK(bt.cursor.sub_step == 1u);
    CHECK((bt.flags & kFlagScrollLock) != 0u);
    bt.cursor.sub_step = 11u;
    bt.vars.bytes[0] = 0u;
    shisu_voyage::StepBoatVoyage(bh, bops);
    CHECK(bt.cursor.sub_step == 12u);

    Act3Fake ar = MakeAct3Fake();
    Host ah = ar.AsHost();
    shisu_voyage::StepBoatArrival(ah);
    CHECK(ar.cursor.sub_step == 1u);
    ar.vars.bytes[0] = 3u;
    shisu_voyage::StepBoatArrival(ah);
    CHECK(ar.clears == 1);

    Act3Fake pr = MakeAct3Fake();
    Host ph = pr.AsHost();
    parch_shisu::ParchOps pops{.lose_ryu_adult_hp = [](void* u, u16 a) { static_cast<Act3Fake*>(u)->hp_lost = a; }};
    pr.cursor.sub_step = 35u;
    pr.vars.bytes[0] = 6u;
    parch_shisu::StepParchShisu(ph, pops);
    CHECK(pr.hp_lost == 0xFFFF);
    CHECK(pr.clears == 1);
}

TEST_CASE("bof3_domain ogre road, mine dragon, and momo tower trigger scripted battles") {
    Act3Fake og = MakeAct3Fake();
    Host oh = og.AsHost();
    ogre_road::OgreOps oops{
        .decrescendo_current_bgm = [](void*, i32, i32) {},
        .active_cam_slot = [](void* u) -> u8 { return static_cast<Act3Fake*>(u)->cam_slot; },
        .set_active_cam_slot = [](void* u, u8 s) { static_cast<Act3Fake*>(u)->cam_slot = s; },
        .spawned_flags = [](void*, u8) -> u8 { return 0u; },
        .spawn_cam_with_angles = [](void*, u8, const SpawnCameraSpec&) {},
        .spawn_ogre_actor = [](void*, u8) {},
        .camera_angle_x = [](void*) -> i16 { return 0; },
        .camera_angle_y = [](void*) -> i16 { return 0; },
        .camera_angle_z = [](void*) -> i16 { return 0; },
    };
    og.cursor.sub_step = 6u;
    og.vars.bytes[0] = 5u;
    ogre_road::StepOgreRoad(oh, oops);
    CHECK(og.last_battle == static_cast<i32>(kBattleWeretiger));

    Act3Fake md = MakeAct3Fake();
    Host mh = md.AsHost();
    mine_dragon::MineDragonOps mops{
        .prepare_camera_scroll = [](void*) {},
        .camera_moving = [](void*) -> u8 { return 0u; },
        .snap_party_and_advance = [](void*) {},
        .spawn_dragon_actor = [](void*, u8) {},
        .decrescendo_current_bgm = [](void*, i32, i32) {},
        .stop_current_bgm = [](void*) {},
        .load_archive_blocking = [](void*, u32) {},
        .spawn_dragon_end_actor = [](void*, u8) {},
        .set_found_gene_flag = [](void*, u32) {},
    };
    md.cursor.sub_step = 12u;
    md.vars.bytes[0] = 0x19u;
    mine_dragon::StepMineDragon(mh, mops);
    CHECK(md.last_battle == static_cast<i32>(kBattleDragonZombie));

    Act3Fake mt = MakeAct3Fake();
    Host mth = mt.AsHost();
    momo_tower::FactoryOps fops{
        .member2_field_mode = [](void*) -> u8 { return 0u; },
        .spawn_slug_actor = [](void*, u8) {},
    };
    mt.cursor.sub_step = 3u;
    mt.vars.bytes[0] = 0x28u;
    momo_tower::StepFactoryBoss(mth, fops);
    CHECK(mt.last_battle == static_cast<i32>(kBattleShroom));
}

TEST_CASE("bof3_domain dragnier surface, oasis, and caer xhan lift progress cleanly") {
    Act3Fake dr = MakeAct3Fake();
    Host dh = dr.AsHost();
    dragnier_surface::DragnierOps dops{
        .actor_slot = [](void* u) -> u8 { return static_cast<Act3Fake*>(u)->actor_slot; },
        .set_actor_slot = [](void* u, u8 s) { static_cast<Act3Fake*>(u)->actor_slot = s; },
        .spawned_flags = [](void*, u8) -> u8 { return 0u; },
        .spawn_cam_current = [](void*, u8, i32, u8) {},
        .spawn_cut_actor = [](void*, u8) {},
        .spawn_typed_actor = [](void*, u8, u8) {},
        .set_cam_tilt = [](void*, i16, i16) {},
        .snap_member2_from_script_actor = [](void*) {},
    };
    dragnier_surface::StepDragnierSurface(dh, dops);
    CHECK(dr.last_area == static_cast<i32>(kAreaDragnierSurface));
    CHECK(dr.cursor.sub_step == 1u);

    Act3Fake oa = MakeAct3Fake();
    Host oh = oa.AsHost();
    desert_lift::OasisOps oops{
        .clear_nina_fatigue = [](void*) {},
        .thread_wait_one = [](void*) {},
    };
    oa.vars.bytes[0] = 2u;
    desert_lift::StepOasis(oh, oops);
    CHECK(oa.last_area == static_cast<i32>(kAreaOasis));

    Act3Fake lf = MakeAct3Fake();
    Host lfh = lf.AsHost();
    desert_lift::LiftOps lops{
        .spawn_lift_camera = [](void*, i16, i16, u8) -> u8 { return 1u; },
        .set_scene_event_flag = [](void*, u32) {},
        .actor_slot = [](void* u) -> u8 { return static_cast<Act3Fake*>(u)->actor_slot; },
        .set_actor_slot = [](void* u, u8 s) { static_cast<Act3Fake*>(u)->actor_slot = s; },
        .spawn_lift_actor = [](void*, u8) {},
        .set_lift_actor_mode = [](void*, u8, u8) {},
        .halve_camera_speed = [](void*) {},
        .bgm_request = [](void*, i32) {},
        .emi_ready = [](void*) -> u8 { return 1u; },
        .wrap_lift_scroll = [](void* u) { ++static_cast<Act3Fake*>(u)->wraps; },
    };
    lf.cursor.sub_step = 17u;
    desert_lift::StepCaerXhanLift(lfh, lops);
    CHECK(lf.wraps == 1);
}

} // namespace
