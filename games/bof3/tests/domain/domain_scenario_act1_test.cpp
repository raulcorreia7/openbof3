#include <bof3/domain/scenario/bunyan_raid.hpp>
#include <bof3/domain/scenario/cedar_woods_house.hpp>
#include <bof3/domain/scenario/chapter_stub.hpp>
#include <bof3/domain/scenario/manor_courtyard.hpp>
#include <bof3/domain/scenario/manor_fights.hpp>
#include <bof3/domain/scenario/manor_infiltration.hpp>
#include <bof3/domain/scenario/mcneil_approach.hpp>
#include <bof3/domain/scenario/rooftop_confrontation.hpp>
#include <bof3/domain/scenario/wyndia_lower.hpp>

#include "../fixtures/scenario_host_fixture.hpp"

#include <doctest/doctest.h>
#include <vector>

namespace {

using namespace bof3;
using namespace bof3::domain::scenario;

using FakeScenario = bof3::test_fixtures::ScenarioHostFixture;

TEST_CASE("bof3_domain chapter stub helpers advance modes and gate debug spawn") {
    Cursor cursor{};
    i32 spawned_count = 0;
    chapter_stub::StubHost sh{.cursor = &cursor};
    chapter_stub::SelectModeEnterArea(sh);
    CHECK(cursor.mode == 1u);
    chapter_stub::ModeEnterArea(sh);
    CHECK(cursor.mode == 2u);
    CHECK(chapter_stub::TestTriggerNone(10, 20) == 0);

    auto find_free = [](void*) -> u8 { return 4u; };
    auto mark = [](void* u, u8, u8 type) {
        CHECK(type == chapter_stub::kDebugActorType);
        ++(*static_cast<i32*>(u));
    };
    chapter_stub::TryDebugSpawn(0u, find_free, mark, &spawned_count);
    CHECK(spawned_count == 0);
    chapter_stub::TryDebugSpawn(kPadR1, find_free, mark, &spawned_count);
    CHECK(spawned_count == 1);
}

TEST_CASE("bof3_domain manor fights advance through Kassen, Gallery, and Upper encounters") {
    FakeScenario fs{};
    Host h = fs.AsHost();
    manor_fights::StepManorFight(h);
    CHECK(fs.cursor.sub_step == 1u);
    CHECK((fs.flags & kFlagScrollLock) != 0u);
    fs.vars.bytes[0] = 0x15u;
    manor_fights::StepManorFight(h);
    fs.vars.bytes[0] = 0x1Fu;
    manor_fights::StepManorFight(h);
    CHECK(fs.last_battle == static_cast<i32>(kBattleKassen));
    fs.vars.bytes[0] = 0x20u;
    manor_fights::StepManorFight(h);
    fs.vars.bytes[0] = 0x25u;
    manor_fights::StepManorFight(h);
    CHECK(fs.clears == 1);
    CHECK((fs.flags & kFlagScrollLock) == 0u);

    FakeScenario gallery{};
    Host gh = gallery.AsHost();
    manor_fights::GalleryOps gops{.camera_angle_y = [](void*) -> i16 { return 64; }};
    gallery.cursor.sub_step = 2u;
    manor_fights::StepGalleryFight(gh, gops);
    CHECK(gallery.spawns == 1);
    CHECK(gallery.cursor.sub_step == 3u);
    gallery.vars.bytes[0] = 0x2Fu;
    manor_fights::StepGalleryFight(gh, gops);
    CHECK(gallery.last_battle == static_cast<i32>(kBattleGaltel));
}

TEST_CASE("bof3_domain manor infiltration, courtyard, and cedar woods house honor branches") {
    FakeScenario fs{};
    Host h = fs.AsHost();
    fs.vars.bytes[0] = 5u;
    manor_infiltration::StepManorCutscene(h);
    CHECK(fs.cursor.sub_step == 1u);
    manor_infiltration::StepManorCutscene(h);
    manor_infiltration::StepManorCutscene(h);
    manor_infiltration::StepManorCutscene(h);
    manor_infiltration::StepManorCutscene(h);
    CHECK(fs.last_area == static_cast<i32>(kAreaMcneilManor));

    FakeScenario house{};
    Host hh = house.AsHost();
    house.cursor.sub_step = 2u;
    house.vars.bytes[0] = 0xC8u;
    cedar_woods_house::ShopOps shops{.open_shop = [](void* u) { ++static_cast<FakeScenario*>(u)->shops; }};
    cedar_woods_house::StepCedarWoodsHouse(hh, shops);
    CHECK(house.shops == 1);
    CHECK(house.cursor.sub_step == 3u);

    FakeScenario court{};
    Host ch = court.AsHost();
    manor_courtyard::ShowBoundaryWarning(ch);
    CHECK(court.last_msg == manor_courtyard::kMsgBoundary);
    CHECK(court.cursor.sub_step == 1u);
}

TEST_CASE("bof3_domain rooftop, bunyan raid, mcneil, and wyndia lower advance cleanly") {
    FakeScenario roof{};
    Host rh = roof.AsHost();
    rooftop_confrontation::RooftopOps rops{
        .lead_tile_x = [](void*) -> i32 { return 0x1B; },
        .lead_tile_y = [](void*) -> i32 { return 0x10; },
        .init_voice23 = [](void*) {},
        .set_scene_mode = [](void*, u8) {},
        .camera_turn_x = [](void*, i32, i32) -> i32 { return 0; },
    };
    rooftop_confrontation::StepRooftopConfrontation(rh, rops);
    CHECK(roof.cursor.sub_step == 1u);
    roof.cursor.sub_step = 57u;
    roof.vars.bytes[0] = 0x23u;
    rooftop_confrontation::StepRooftopConfrontation(rh, rops);
    CHECK(roof.last_battle == static_cast<i32>(kBattleNueMountGlaus));

    FakeScenario mc{};
    Host mh = mc.AsHost();
    mcneil_approach::McneilOps mops{
        .step_camera_offset_z = [](void*, i16, i16, bool) {},
        .seed_lead_actor = [](void*, i32) {},
    };
    mc.cursor.sub_step = 13u;
    mcneil_approach::StepMcneil(mh, mops);
    CHECK(mc.last_msg == mcneil_approach::kMsgMcneil);
    CHECK(mc.cursor.sub_step == 14u);

    FakeScenario wl{};
    Host wh = wl.AsHost();
    wyndia_lower::StepWyndiaLower(wh);
    CHECK(wl.cursor.sub_step == 1u);
    wl.vars.bytes[0] = 4u;
    wyndia_lower::StepWyndiaLower(wh);
    CHECK(wl.cursor.timer == 60u);
    CHECK(wl.cursor.sub_step == 2u);
}

} // namespace
