#include <bof3/domain/scenario/arena_entry.hpp>
#include <bof3/domain/scenario/emitai_match.hpp>
#include <bof3/domain/scenario/fairy_dolphin.hpp>
#include <bof3/domain/scenario/garr_match.hpp>
#include <bof3/domain/scenario/gisshan_camp.hpp>
#include <bof3/domain/scenario/shisu_voyage.hpp>
#include <bof3/domain/scenario/wyndia_castle.hpp>

#include <doctest/doctest.h>

namespace {

using namespace bof3;
using namespace bof3::domain::scenario;

struct Act2Fake {
    Cursor cursor{};
    ScriptVars vars{};
    u16 flags{};
    u8 request{};
    u8 busy{};
    u8 draw_flags{};
    u8 emi_idx{1u};
    u8 xa_done{1u};
    u16 msg_flags{kFrontendConfirm};
    u32 flags_bits{};
    i32 last_area{-1};
    i32 last_battle{-1};
    u32 last_msg{};
    i32 clears{};
    i32 rocks_called{};
    i8 voice_target{20};
    u16 items_have{1u};

    static Act2Fake* self(void* u) noexcept { return static_cast<Act2Fake*>(u); }

    Host host() noexcept {
        return {
            .user = this,
            .cursor = &cursor,
            .vars = &vars,
            .setup_party = [](void*, i32) {},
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
            .find_free_spawned = [](void*) -> u8 { return 1u; },
            .spawn_camera_actor = [](void*, u8, const SpawnCameraSpec&) {},
            .set_area_draw_flags = [](void* u, u8 f) { self(u)->draw_flags = f; },
            .window_busy = [](void* u) -> u8 { return self(u)->busy; },
            .game_request = [](void* u) -> u8 { return self(u)->request; },
            .set_game_request = [](void* u, u8 r) { self(u)->request = r; },
            .game_flags = [](void* u) -> u16 { return self(u)->flags; },
            .set_game_flags = [](void* u, u16 f) { self(u)->flags = f; },
            .set_prev_selection = [](void*, u8) {},
            .set_entry_mode = [](void*, u8) {},
            .set_request_type = [](void*, u8) {},
            .party_size = [](void*) -> u8 { return 3u; },
            .lead_char_id = [](void*) -> u8 { return kCharRyuAdult; },
            .emi_char_index = [](void* u) -> u8 { return self(u)->emi_idx; },
            .bgm_id = [](void*) -> u8 { return 0u; },
            .message_flags = [](void* u) -> u16 { return self(u)->msg_flags; },
            .message_request = [](void*) -> u16 { return 0u; },
        };
    }
};

TEST_CASE("bof3_domain wyndia castle and fairy dolphin advance through transitions") {
    Act2Fake wc{};
    Host wh = wc.host();
    wyndia_castle::CastleOps cops{.camera_moving = [](void*) -> u8 { return 0u; }};
    wyndia_castle::step_wyndia_castle(wh, cops);
    CHECK(wc.cursor.sub_step == 1u);
    wc.vars.bytes[0] = 0x08u;
    wyndia_castle::step_wyndia_castle(wh, cops);
    CHECK(wc.last_area == static_cast<i32>(kAreaWyndiaCastle));
    wc.cursor.sub_step = 10u;
    wc.vars.bytes[0] = 2u;
    wyndia_castle::step_wyndia_castle(wh, cops);
    CHECK(wc.clears == 1);

    Act2Fake fd{};
    Host fh = fd.host();
    fd.cursor.sub_step = 4u;
    fairy_dolphin::step_fairy_dolphin(fh);
    CHECK(fd.last_area == static_cast<i32>(kAreaFairyVillageDolphin));
    CHECK(fd.cursor.sub_step == 5u);
}

TEST_CASE("bof3_domain arena entry, garr match, and emitai match route by character index") {
    Act2Fake ar{};
    Host ah = ar.host();
    arena_entry::step_prompt_arena_entry(ah);
    CHECK(ar.last_msg == arena_entry::kMsgPromptAlt);
    CHECK(ar.cursor.sub_step == 1u);

    Act2Fake gm{};
    Host gh = gm.host();
    garr_match::GarrOps gops{
        .lead_pos_x = [](void*) -> i32 { return tile_coord(10); },
        .lead_pos_y = [](void*) -> i32 { return tile_coord(20); },
    };
    gm.cursor.sub_step = 10u;
    gm.vars.bytes[0] = 0x0Bu;
    garr_match::step_garr_match(gh, gops);
    CHECK(gm.last_battle == static_cast<i32>(kBattleContestGarr));

    Act2Fake em{};
    Host eh = em.host();
    emitai_match::EmitaiOps eops{
        .init_voice16 = [](void* u) { static_cast<Act2Fake*>(u)->voice_target = 127; },
        .sweep_voice16 = [](void* u) { static_cast<Act2Fake*>(u)->voice_target = 4; },
        .voice16_target = [](void* u) -> i8 { return static_cast<Act2Fake*>(u)->voice_target; },
    };
    em.cursor.sub_step = 11u;
    emitai_match::step_emitai_fight(eh, eops);
    CHECK(em.cursor.sub_step == 12u);
}

TEST_CASE("bof3_domain gisshan camp and shisu ingredients handle volcano and inventory checks") {
    Act2Fake gs{};
    Host gh = gs.host();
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
    gisshan_camp::step_gisshan_battle(gh, gops);
    CHECK(gs.rocks_called == 1);
    gs.cursor.sub_step = 10u;
    gs.vars.bytes[0] = 0x12u;
    gisshan_camp::step_gisshan_battle(gh, gops);
    CHECK(gs.last_battle == static_cast<i32>(kBattleGisshan));

    Act2Fake sh{};
    Host shh = sh.host();
    shisu_voyage::ShisuOps sops{
        .item_count = [](void* u, u32, u32, i32) -> u16 { return static_cast<Act2Fake*>(u)->items_have; },
    };
    sh.cursor.sub_step = 10u;
    shisu_voyage::step_shisu_ingredients(shh, sops);
    CHECK(sh.cursor.sub_step == 15u);
    sh.cursor.sub_step = 10u;
    sh.items_have = 0u;
    shisu_voyage::step_shisu_ingredients(shh, sops);
    CHECK(sh.cursor.sub_step == 11u);
}

} // namespace
