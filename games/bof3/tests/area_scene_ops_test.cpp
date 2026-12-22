#include <bof3/domain/world/area_exits.hpp>
#include <bof3/domain/world/inn_scene.hpp>
#include <bof3/domain/world/party_sprites.hpp>
#include <bof3/domain/world/party_walk_step.hpp>
#include <bof3/domain/world/scene_actors.hpp>
#include <bof3/domain/world/scene_camera.hpp>
#include <bof3/domain/world/world_projection.hpp>

#include <array>
#include <doctest/doctest.h>

namespace {

using namespace bof3::domain::world;

constexpr bof3::u32 kTestArenaScenesAddr = 0x800E3800u;

bof3::i32 g_draw_calls = 0;
bof3::i32 g_msg_started = -1;
bof3::i32 g_script_active = 0;
bof3::i32 g_bgm_paused = -1;
bof3::i32 g_bgm_resumed = -1;
bof3::i32 g_xa_started = 0;
bof3::i32 g_stats_rebuilt = 0;
std::array<bof3::u8, 64> g_fake_arena{};

void* fake_host_ptr(bof3::u32) {
    return g_fake_arena.data();
}

void reset_state() {
    g_draw_calls = 0;
    g_msg_started = -1;
    g_script_active = 0;
    g_bgm_paused = -1;
    g_bgm_resumed = -1;
    g_xa_started = 0;
    g_stats_rebuilt = 0;
    g_fake_arena.fill(0u);
}

} // namespace

TEST_CASE("world domain: party update, scene record lookup, and cell hook dispatch") {
    reset_state();
    CHECK(kActorStride == 0xA8u);
    CHECK(kPartyMemberStride == 0x150u);
    CHECK(kCharacterStatusOffset == 0x0Cu);

    std::array<bof3::u8, kPartyActorCount * kActorStride> party{};
    write_at<bof3::u8>(party.data(), kActorFlagsOffset, kActorFlagInUse);
    write_at<bof3::u8>(party.data() + kActorStride, kActorFlagsOffset, kActorFlagInUse | kActorFlagHidden);
    update_party_actors(party.data(), [](bof3::u8*) {}, []() { ++g_draw_calls; });
    CHECK(g_draw_calls == 1);

    g_fake_arena[0] = 2u;
    std::array<bof3::u8, 2 * kSceneActorDefStride> defs{};
    write_at<bof3::u16>(defs.data() + kSceneActorDefStride, 0u, 0x0042u);
    defs[kSceneActorDefStride + 2u] = 0x55u;
    defs[kSceneActorDefStride + 4u] = 9u;
    defs[kSceneActorDefStride + 5u] = 10u;
    defs[kSceneActorDefStride + 6u] = 3u;
    defs[kSceneActorDefStride + 7u] = 7u;
    std::array<bof3::u8, 0x100> pairs{};
    pairs[0x42u * 2u] = 0x11u;
    pairs[0x42u * 2u + 1u] = 0x22u;
    std::array<bof3::u8, kActorStride> self{};
    CHECK(select_scene_record(self.data(), 0x0042, defs.data(), pairs.data(), kTestArenaScenesAddr, &fake_host_ptr) ==
          0);
    CHECK(read_at<bof3::u8>(self.data(), kActorClutSelectOffset) == 0x55u);
    CHECK(read_at<bof3::u8>(self.data(), kActorSheetPageOffset) == 9u);
    CHECK(read_at<bof3::u16>(self.data(), kActorScriptSectionOffset) == 7u);
    CHECK(read_at<bof3::u32>(self.data(), kActorVoiceFlagsRawOffset) == 0x11u);
    CHECK(read_at<bof3::u8>(self.data(), kActorRotationOffset) == 0x22u);
    CHECK(select_scene_record(self.data(), 0x0099, defs.data(), pairs.data(), kTestArenaScenesAddr, &fake_host_ptr) ==
          1);

    const std::array<CellHookEntry, 1> hooks{
        CellHookEntry{.area_id = 0x24u, .fn = [](bof3::i32 x, bof3::i32 y) { return static_cast<bof3::i8>(x + y); }},
    };
    const std::span<const CellHookEntry> hook_span{hooks.data(), hooks.size()};
    CHECK(run_cell_hook(
              3, 4, 0x24u, [](bof3::i32, bof3::i32) -> bof3::i8 { return 0; }, []() -> bof3::i8 { return 9; },
              hook_span) == 7);
    CHECK(run_cell_hook(
              3, 4, 0x4Cu, [](bof3::i32, bof3::i32) -> bof3::i8 { return 0; }, []() -> bof3::i8 { return 9; },
              hook_span) == 9);
    CHECK(run_cell_hook(
              3, 4, 0x24u, [](bof3::i32, bof3::i32) -> bof3::i8 { return 1; }, []() -> bof3::i8 { return 9; },
              hook_span) == 1);
}

TEST_CASE("world domain: link resolution, inn state machine, and projection") {
    reset_state();
    std::array<bof3::u8, 0x498> game{};
    std::array<bof3::u8, 0x20> game_area{};
    std::array<bof3::u8, 0x80> scratch{};
    std::array<bof3::u8, 0x800> save{};
    std::array<bof3::u8, 0x80> area_load{};
    std::array<bof3::u8, kLocaleStride> link{};
    link[0] = 5u;
    link[1] = 8u;
    write_at<bof3::u16>(link.data(), 2u, 0x0012u);
    write_at<bof3::u16>(link.data(), 4u, 0x0100u);
    write_at<bof3::u16>(link.data(), 6u, 0x0200u);
    link[8] = 0u;
    link[9] = 2u;
    link[10] = 0x35u;
    write_at<const bof3::u8*>(area_load.data(), kAreaLoadExitsOffset, link.data());
    write_at<bof3::i8>(area_load.data(), kAreaLoadLastExitOffset, 0);
    const std::array<bof3::u16, 12> world_ids{0x0012u};
    const std::array<bof3::u8, kMusicChoiceStride> music_choices{};
    const LinkRequestContext link_ctx{
        .game = game.data(),
        .game_area = game_area.data(),
        .scratchpad = scratch.data(),
        .save_data = save.data(),
        .area_load = area_load.data(),
        .world_map_area_ids = {world_ids.data(), 11u},
        .music_choices = music_choices.data(),
        .test_flag = [](const bof3::u8*, bof3::i32) { return 0; },
        .find_zone = [](bof3::i16, bof3::i16, bof3::u16) -> const bof3::u8* {
            static constexpr bof3::u8 kZone[8]{0u, 0u, 0u, 0u, 0u, 2u, 0x17u, 0u};
            return kZone;
        },
    };
    CHECK(request_link_at_cell(6, 8, link_ctx) == 0);
    CHECK(read_at<bof3::u16>(game_area.data(), kGameAreaReqAreaIdOffset) == 0x0012u);
    CHECK(read_at<bof3::u8>(game_area.data(), kGameAreaReqFacingOffset) == 0x05u);
    CHECK(scratch[kScratchByte1Offset] == 3u);
    CHECK(read_at<bof3::u8>(game_area.data(), kGameAreaReqTypeOffset) == 11u);
    CHECK(read_at<bof3::u8>(game_area.data(), kGameAreaPrevSelectionOffset) == 0x17u);
    CHECK(request_link_at_cell(9, 9, link_ctx) == 1);

    // Verify dynamic Span-based lookup beyond 11 entries.
    const std::array<bof3::u16, 13> extended_ids{0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0x0099u};
    write_at<bof3::u16>(game_area.data(), kGameAreaReqAreaIdOffset, 0x0099u);
    pick_entry_request_type(game_area.data(), {extended_ids.data(), extended_ids.size()});
    CHECK(read_at<bof3::u8>(game_area.data(), kGameAreaReqTypeOffset) == kWorldMapRequestType);

    std::array<bof3::u8, 4 * kSysThreadStride> threads{};
    bof3::u8 draw_flags = kAreaDrawAllFlags;
    bof3::i8 font_param = 0;
    bof3::u8 shop_type = 0u;
    bof3::u8 menu_step = 9u;
    bof3::u8 stock_param = 9u;
    save[kSaveBgmIdOffset] = 0x21u;
    const InnSceneContext inn_ctx{
        .save_data = save.data(),
        .sys_threads = threads.data(),
        .area_draw_flags = &draw_flags,
        .menu_font_param = &font_param,
        .shop_screen_type = &shop_type,
        .menu_step = &menu_step,
        .shop_stock_param = &stock_param,
        .set_script_active = []() { ++g_script_active; },
        .clear_script_active = []() { --g_script_active; },
        .ui_mode_set = [](bof3::u8) {},
        .rebuild_party_stats = []() { ++g_stats_rebuilt; },
        .bgm_pause = [](bof3::i32 id) { g_bgm_paused = id; },
        .bgm_resume = [](bof3::i32 id) { g_bgm_resumed = id; },
        .xa_start_stream = []() { ++g_xa_started; },
        .xa_is_idle = []() { return 1; },
        .message_start_area = [](bof3::i32 id) { g_msg_started = id; },
    };
    run_inn_scene(inn_ctx);
    CHECK(g_script_active == 1);
    run_inn_scene(inn_ctx);
    CHECK(g_stats_rebuilt == 1);
    CHECK(g_bgm_paused == 0x21);
    CHECK(g_xa_started == 1);
    run_inn_scene(inn_ctx);
    CHECK(g_bgm_resumed == 0x21);
    CHECK(draw_flags == kAreaDrawAllFlags);

    const bof3::i32 world_pos[3]{0x800000, 0x800000, 0x00040000};
    const bof3::i16 screen_xy[2]{20, -10};
    bof3::i16 out_xy[2]{99, 99};
    project_world_point(world_pos, screen_xy, out_xy,
                        [](const bof3::i16*, bof3::i32* proj, bof3::i64*) { proj[2] = 0; });
    CHECK(out_xy[0] == 0);
    CHECK(out_xy[1] == 0);
    project_world_point(world_pos, screen_xy, out_xy,
                        [](const bof3::i16*, bof3::i32* proj, bof3::i64*) { proj[2] = 500; });
    CHECK(out_xy[0] == 40);
    CHECK(out_xy[1] == -20);
}

TEST_CASE("world domain: scene camera init and walk step") {
    std::array<bof3::u8, 0x498> game{};
    std::array<bof3::u8, kActorStride> self{};
    write_at<bof3::u8*>(game.data(), kGameCurrentOffset, game.data());
    write_at<bof3::u8>(game.data(), kPartyMemberStatusFieldFlagsOffset, 0x5Au);
    write_at<bof3::i32>(game.data(), kActorPosXOffset, 0x1000);
    write_at<bof3::i32>(game.data(), kActorPosYOffset, 0x2000);
    write_at<bof3::i32>(game.data(), kActorPosZOffset, 0x3000);
    write_at<bof3::u8>(self.data(), kActorModeOffset, 1u);
    init_scene_camera(self.data(), game.data());
    CHECK(read_at<bof3::u8>(self.data(), kActorParamOffset) == 0x5Au);
    CHECK(read_at<bof3::u8>(self.data(), kActorModeOffset) == 2u);
    CHECK(read_at<bof3::i32>(self.data(), kActorPosXOffset) == 0x1000);

    std::array<bof3::u8, 0x80> scratch{};
    const std::array<bof3::u8, 8> route_speed{1u, 1u, 1u, 2u, 4u, 1u, 1u, 1u};
    const std::array<FacingOffset32, 8> facing{FacingOffset32{10, 0}};
    write_at<bof3::u8>(self.data(), kActorDirectionOffset, 0u);
    write_at<bof3::i32>(self.data(), kActorPosXOffset, 100);
    write_at<bof3::i32>(self.data(), kActorPosYOffset, 200);
    const bof3::i32 result = check_party_walk_step(
        self.data(), game.data(), scratch.data(), route_speed.data(), facing.data(), []() { return 1; },
        [](bof3::i32, bof3::i32, bof3::i32) { return 0; }, [](bof3::i32, bof3::i32) {});
    CHECK(result == 0);
    CHECK(read_at<bof3::u8>(self.data(), kActorTimerOffset) == 8u);
    CHECK(read_at<bof3::i32>(scratch.data(), kScratchWord2Offset) == 260);
}
