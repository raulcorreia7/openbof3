#include <bof3/domain/scenario/arena_entry.hpp>
#include <bof3/domain/scenario/emitai_match.hpp>
#include <bof3/domain/scenario/fairy_dolphin.hpp>
#include <bof3/domain/scenario/garr_match.hpp>
#include <bof3/domain/scenario/gisshan_camp.hpp>
#include <bof3/domain/scenario/shisu_voyage.hpp>
#include <bof3/domain/scenario/wyndia_castle.hpp>

#include "../fixtures/scenario_host_fixture.hpp"

#include <doctest/doctest.h>

namespace {

using namespace bof3;
using namespace bof3::domain::scenario;

using Act2Fake = bof3::test_fixtures::ScenarioHostFixture;

Act2Fake MakeAct2Fake() noexcept {
    Act2Fake fake{};
    fake.lead_id = kCharRyuAdult;
    fake.msg_flags = kFrontendConfirm;
    fake.free_slot = 1u;
    return fake;
}

TEST_CASE("bof3_domain wyndia castle and fairy dolphin advance through transitions") {
    Act2Fake wc = MakeAct2Fake();
    Host wh = wc.AsHost();
    wyndia_castle::CastleOps cops{.camera_moving = [](void*) -> u8 { return 0u; }};
    wyndia_castle::StepWyndiaCastle(wh, cops);
    CHECK(wc.cursor.sub_step == 1u);
    wc.vars.bytes[0] = 0x08u;
    wyndia_castle::StepWyndiaCastle(wh, cops);
    CHECK(wc.last_area == static_cast<i32>(kAreaWyndiaCastle));
    wc.cursor.sub_step = 10u;
    wc.vars.bytes[0] = 2u;
    wyndia_castle::StepWyndiaCastle(wh, cops);
    CHECK(wc.clears == 1);

    Act2Fake fd = MakeAct2Fake();
    Host fh = fd.AsHost();
    fd.cursor.sub_step = 4u;
    fairy_dolphin::StepFairyDolphin(fh);
    CHECK(fd.last_area == static_cast<i32>(kAreaFairyVillageDolphin));
    CHECK(fd.cursor.sub_step == 5u);
}

TEST_CASE("bof3_domain arena entry, garr match, and emitai match route by character index") {
    Act2Fake ar = MakeAct2Fake();
    Host ah = ar.AsHost();
    arena_entry::StepPromptArenaEntry(ah);
    CHECK(ar.last_msg == arena_entry::kMsgPromptAlt);
    CHECK(ar.cursor.sub_step == 1u);

    Act2Fake gm = MakeAct2Fake();
    Host gh = gm.AsHost();
    garr_match::GarrOps gops{
        .lead_pos_x = [](void*) -> i32 { return TileCoord(10); },
        .lead_pos_y = [](void*) -> i32 { return TileCoord(20); },
    };
    gm.cursor.sub_step = 10u;
    gm.vars.bytes[0] = 0x0Bu;
    garr_match::StepGarrMatch(gh, gops);
    CHECK(gm.last_battle == static_cast<i32>(kBattleContestGarr));

    Act2Fake em = MakeAct2Fake();
    Host eh = em.AsHost();
    emitai_match::EmitaiOps eops{
        .init_voice16 = [](void* u) { static_cast<Act2Fake*>(u)->voice_target = 127; },
        .sweep_voice16 = [](void* u) { static_cast<Act2Fake*>(u)->voice_target = 4; },
        .voice16_target = [](void* u) -> i8 { return static_cast<Act2Fake*>(u)->voice_target; },
    };
    em.cursor.sub_step = 11u;
    emitai_match::StepEmitaiFight(eh, eops);
    CHECK(em.cursor.sub_step == 12u);
}

TEST_CASE("bof3_domain gisshan camp and shisu ingredients handle volcano and inventory checks") {
    Act2Fake gs = MakeAct2Fake();
    Host gh = gs.AsHost();
    gisshan_camp::GisshanOps gops{
        .spawn_lead_indicator = [](void*, u8) {},
        .set_member0_param = [](void*, u8) {},
        .member0_param = [](void*) -> u8 { return 0u; },
        .spawned_flags = [](void*, u8) -> u8 { return 0u; },
        .spawn_volcano_pillar = [](void*, u8) {},
        .spawn_camera_current_z = [](void*, u8, i32, u8) {},
        .spawn_volcano_rocks = [](void* u, u16) { ++static_cast<Act2Fake*>(u)->rocks_called; },
    };
    gs.cursor.sub_step = 8u;
    gisshan_camp::StepGisshanBattle(gh, gops);
    CHECK(gs.rocks_called == 1);
    gs.cursor.sub_step = 10u;
    gs.vars.bytes[0] = 0x12u;
    gisshan_camp::StepGisshanBattle(gh, gops);
    CHECK(gs.last_battle == static_cast<i32>(kBattleGisshan));

    Act2Fake sh = MakeAct2Fake();
    Host shh = sh.AsHost();
    shisu_voyage::ShisuOps sops{
        .item_count = [](void* u, u32, u32, i32) -> u16 { return static_cast<Act2Fake*>(u)->items_have; },
    };
    sh.cursor.sub_step = 10u;
    shisu_voyage::StepShisuIngredients(shh, sops);
    CHECK(sh.cursor.sub_step == 15u);
    sh.cursor.sub_step = 10u;
    sh.items_have = 0u;
    shisu_voyage::StepShisuIngredients(shh, sops);
    CHECK(sh.cursor.sub_step == 11u);
}

} // namespace
