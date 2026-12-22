#include <bof3/domain/scenario/bunyan_raid.hpp>
#include <bof3/domain/scenario/cedar_woods_house.hpp>
#include <bof3/domain/scenario/chapter_stub.hpp>
#include <bof3/domain/scenario/manor_courtyard.hpp>
#include <bof3/domain/scenario/manor_fights.hpp>
#include <bof3/domain/scenario/manor_infiltration.hpp>
#include <bof3/domain/scenario/mcneil_approach.hpp>
#include <bof3/domain/scenario/rooftop_confrontation.hpp>
#include <bof3/domain/scenario/wyndia_lower.hpp>

#include <doctest/doctest.h>
#include <vector>

namespace {

using namespace bof3;
using namespace bof3::domain::scenario;

struct FakeScenario {
    Cursor cursor{};
    ScriptVars vars{};
    u16 flags{};
    u8 request{};
    u8 busy{};
    u8 draw_flags{};
    u8 party_sz{3u};
    u8 lead_id{kCharRyuYoung};
    u8 emi_idx{1u};
    u8 bgm{};
    u16 msg_flags{};
    u16 msg_req{};
    u8 free_slot{2u};
    u8 xa_done{1u};
    u32 flags_bits{};
    i32 last_area{-1};
    i32 last_battle{-1};
    u32 last_msg{};
    i32 clears{};
    i32 spawns{};
    i32 shops{};
    std::vector<i32> party_presets;

    static FakeScenario* self(void* u) noexcept { return static_cast<FakeScenario*>(u); }

    Host host() noexcept {
        return {
            .user = this,
            .cursor = &cursor,
            .vars = &vars,
            .setup_party = [](void* u, i32 p) { self(u)->party_presets.push_back(p); },
            .run_scenario = [](void*, i32) {},
            .scenario_dispatch = [](void*, i32) {},
            .start_scroll = [](void*, i32) {},
            .advance_scroll = [](void*, i32) {},
            .battle_encounter = [](void*, i32, i32, i32) {},
            .battle_scripted = [](void* u, i32 id) { self(u)->last_battle = id; },
            .area_change = [](void* u, i32 a, i32, i32, i32) { self(u)->last_area = a; },
            .clear_script = [](void* u) { self(u)->clears++; },
            .set_script = [](void*) {},
            .set_flag = [](void* u, u32 b) { self(u)->flags_bits |= (1u << (b & 31u)); },
            .clear_flag = [](void* u, u32 b) { self(u)->flags_bits &= ~(1u << (b & 31u)); },
            .test_flag = [](void* u, u32 b) -> u8 { return ((self(u)->flags_bits >> (b & 31u)) & 1u) != 0u ? 1u : 0u; },
            .set_ui_mode = [](void*, i32) {},
            .start_message = [](void* u, u32 m) { self(u)->last_msg = m; },
            .play_se = [](void*, u32) {},
            .bgm_play = [](void*, i32, i32, i32) {},
            .bgm_pause = [](void*, i32) {},
            .bgm_resume = [](void*, i32) {},
            .bgm_fade_out = [](void*, i32, i32, i32) {},
            .seq_fade_out = [](void*, i32, i32, i32, i32) {},
            .seq_stop = [](void*, i32, i32) {},
            .seq_play = [](void*, i32, i32, i32, i32) {},
            .xa_start = [](void*, i32, i32) {},
            .xa_idle = [](void* u) -> u8 { return self(u)->xa_done; },
            .rebuild_party = [](void*) {},
            .find_free_spawned = [](void* u) -> u8 { return self(u)->free_slot; },
            .spawn_camera_actor = [](void* u, u8, const SpawnCameraSpec&) { self(u)->spawns++; },
            .set_area_draw_flags = [](void* u, u8 f) { self(u)->draw_flags = f; },
            .window_busy = [](void* u) -> u8 { return self(u)->busy; },
            .game_request = [](void* u) -> u8 { return self(u)->request; },
            .set_game_request = [](void* u, u8 r) { self(u)->request = r; },
            .game_flags = [](void* u) -> u16 { return self(u)->flags; },
            .set_game_flags = [](void* u, u16 f) { self(u)->flags = f; },
            .set_prev_selection = [](void*, u8) {},
            .set_entry_mode = [](void*, u8) {},
            .set_request_type = [](void*, u8) {},
            .party_size = [](void* u) -> u8 { return self(u)->party_sz; },
            .lead_char_id = [](void* u) -> u8 { return self(u)->lead_id; },
            .emi_char_index = [](void* u) -> u8 { return self(u)->emi_idx; },
            .bgm_id = [](void* u) -> u8 { return self(u)->bgm; },
            .message_flags = [](void* u) -> u16 { return self(u)->msg_flags; },
            .message_request = [](void* u) -> u16 { return self(u)->msg_req; },
        };
    }
};

TEST_CASE("bof3_domain chapter stub helpers advance modes and gate debug spawn") {
    Cursor cursor{};
    i32 spawned_count = 0;
    chapter_stub::StubHost sh{.cursor = &cursor};
    chapter_stub::select_mode_enter_area(sh);
    CHECK(cursor.mode == 1u);
    chapter_stub::mode_enter_area(sh);
    CHECK(cursor.mode == 2u);
    CHECK(chapter_stub::test_trigger_none(10, 20) == 0);

    auto find_free = [](void*) -> u8 { return 4u; };
    auto mark = [](void* u, u8, u8 type) {
        CHECK(type == chapter_stub::kDebugActorType);
        ++(*static_cast<i32*>(u));
    };
    chapter_stub::try_debug_spawn(0u, find_free, mark, &spawned_count);
    CHECK(spawned_count == 0);
    chapter_stub::try_debug_spawn(kPadR1, find_free, mark, &spawned_count);
    CHECK(spawned_count == 1);
}

TEST_CASE("bof3_domain manor fights advance through Kassen, Gallery, and Upper encounters") {
    FakeScenario fs{};
    Host h = fs.host();
    manor_fights::step_manor_fight(h);
    CHECK(fs.cursor.sub_step == 1u);
    CHECK((fs.flags & kFlagScrollLock) != 0u);
    fs.vars.bytes[0] = 0x15u;
    manor_fights::step_manor_fight(h);
    fs.vars.bytes[0] = 0x1Fu;
    manor_fights::step_manor_fight(h);
    CHECK(fs.last_battle == static_cast<i32>(kBattleKassen));
    fs.vars.bytes[0] = 0x20u;
    manor_fights::step_manor_fight(h);
    fs.vars.bytes[0] = 0x25u;
    manor_fights::step_manor_fight(h);
    CHECK(fs.clears == 1);
    CHECK((fs.flags & kFlagScrollLock) == 0u);

    FakeScenario gallery{};
    Host gh = gallery.host();
    manor_fights::GalleryOps gops{.camera_angle_y = [](void*) -> i16 { return 64; }};
    gallery.cursor.sub_step = 2u;
    manor_fights::step_gallery_fight(gh, gops);
    CHECK(gallery.spawns == 1);
    CHECK(gallery.cursor.sub_step == 3u);
    gallery.vars.bytes[0] = 0x2Fu;
    manor_fights::step_gallery_fight(gh, gops);
    CHECK(gallery.last_battle == static_cast<i32>(kBattleGaltel));
}

TEST_CASE("bof3_domain manor infiltration, courtyard, and cedar woods house honor branches") {
    FakeScenario fs{};
    Host h = fs.host();
    fs.vars.bytes[0] = 5u;
    manor_infiltration::step_manor_cutscene(h);
    CHECK(fs.cursor.sub_step == 1u);
    manor_infiltration::step_manor_cutscene(h);
    manor_infiltration::step_manor_cutscene(h);
    manor_infiltration::step_manor_cutscene(h);
    manor_infiltration::step_manor_cutscene(h);
    CHECK(fs.last_area == static_cast<i32>(kAreaMcneilManor));

    FakeScenario house{};
    Host hh = house.host();
    house.cursor.sub_step = 2u;
    house.vars.bytes[0] = 0xC8u;
    cedar_woods_house::ShopOps shops{.open_shop = [](void* u) { ++static_cast<FakeScenario*>(u)->shops; }};
    cedar_woods_house::step_cedar_woods_house(hh, shops);
    CHECK(house.shops == 1);
    CHECK(house.cursor.sub_step == 3u);

    FakeScenario court{};
    Host ch = court.host();
    manor_courtyard::show_boundary_warning(ch);
    CHECK(court.last_msg == manor_courtyard::kMsgBoundary);
    CHECK(court.cursor.sub_step == 1u);
}

TEST_CASE("bof3_domain rooftop, bunyan raid, mcneil, and wyndia lower advance cleanly") {
    FakeScenario roof{};
    Host rh = roof.host();
    rooftop_confrontation::RooftopOps rops{
        .lead_tile_x = [](void*) -> i32 { return 0x1B; },
        .lead_tile_y = [](void*) -> i32 { return 0x10; },
        .init_voice23 = [](void*) {},
        .set_scene_mode = [](void*, u8) {},
        .camera_turn_x = [](void*, i32, i32) -> i32 { return 0; },
    };
    rooftop_confrontation::step_rooftop_confrontation(rh, rops);
    CHECK(roof.cursor.sub_step == 1u);
    roof.cursor.sub_step = 57u;
    roof.vars.bytes[0] = 0x23u;
    rooftop_confrontation::step_rooftop_confrontation(rh, rops);
    CHECK(roof.last_battle == static_cast<i32>(kBattleNueMountGlaus));

    FakeScenario mc{};
    Host mh = mc.host();
    mcneil_approach::McneilOps mops{
        .step_camera_offset_z = [](void*, i16, i16, bool) {},
        .seed_lead_actor = [](void*, i32) {},
    };
    mc.cursor.sub_step = 13u;
    mcneil_approach::step_mcneil(mh, mops);
    CHECK(mc.last_msg == mcneil_approach::kMsgMcneil);
    CHECK(mc.cursor.sub_step == 14u);

    FakeScenario wl{};
    Host wh = wl.host();
    wyndia_lower::step_wyndia_lower(wh);
    CHECK(wl.cursor.sub_step == 1u);
    wl.vars.bytes[0] = 4u;
    wyndia_lower::step_wyndia_lower(wh);
    CHECK(wl.cursor.timer == 60u);
    CHECK(wl.cursor.sub_step == 2u);
}

} // namespace
