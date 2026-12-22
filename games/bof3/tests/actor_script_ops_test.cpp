#include <bof3/domain/actor/actor_navigation.hpp>
#include <bof3/domain/actor/actor_spawn.hpp>
#include <bof3/domain/actor/actor_tint_fade.hpp>
#include <bof3/domain/actor/script_sound_ops.hpp>
#include <bof3/domain/actor/script_stage_ops.hpp>

#include <array>
#include <doctest/doctest.h>

namespace {

using namespace bof3::domain::actor;

bof3::i32 g_last_se = -1;
bof3::i32 g_last_bgm = -1;
bof3::i32 g_last_seq_sum = 0;
bof3::i32 g_last_cue = -1;
bof3::i32 g_route_calls = 0;
bof3::u8 g_last_route = 0xFFu;
bof3::i32 g_free_fade_slot = -1;
bof3::i32 g_scroll_adv = -1;
bof3::i32 g_cell_writes = 0;
bof3::i32 g_script_sel = -1;
bof3::i32 g_facing_calls = 0;
bof3::u8* g_fake_self = nullptr;

void reset_state() {
    g_last_se = -1;
    g_last_bgm = -1;
    g_last_seq_sum = 0;
    g_last_cue = -1;
    g_route_calls = 0;
    g_last_route = 0xFFu;
    g_free_fade_slot = -1;
    g_scroll_adv = -1;
    g_cell_writes = 0;
    g_script_sel = -1;
    g_facing_calls = 0;
    g_fake_self = nullptr;
}

} // namespace

TEST_CASE("domain::actor: sound opcodes and cursor advancement") {
    reset_state();
    std::array<bof3::u8, 16> state{};
    const std::array<bof3::u8, 16> stream{
        kSoundOpPlaySEPage2, 0x24u, kSoundOpPlayBGM, 0x11u, kSoundOpPlaySeq, 0x01u, 0x02u, 0x40u,
        kSoundOpPlayCue,     0x01u, 0x02u,           0x09u,
    };
    const SoundOpsContext ctx{
        .se_play = [](bof3::i32 id) { g_last_se = id; },
        .bgm_play = [](bof3::i32 id, bof3::i32, bof3::i32) { g_last_bgm = id; },
        .bgm_fade_out = [](bof3::i32, bof3::i32, bof3::i32) {},
        .bgm_start = [](bof3::i32, bof3::i32, bof3::i32) {},
        .seq_play = [](bof3::i32 a, bof3::i32 b, bof3::i32 c, bof3::i32 d) { g_last_seq_sum = a + b + c + d; },
        .seq_stop = [](bof3::i32, bof3::i32) {},
        .seq_fade_in = [](bof3::i32, bof3::i32, bof3::i32, bof3::i32) {},
        .start_decrescendo = [](bof3::i32, bof3::i32, bof3::i32, bof3::i32) {},
        .se_queue_volume = [](bof3::i32, bof3::i32, bof3::i32) {},
        .play_cue_by_distance = [](bof3::i32 id, bof3::i32 dist) { g_last_cue = id + dist; },
    };

    run_sound_opcode(state.data(), stream.data(), ctx);
    CHECK(g_last_se == 0x224);
    CHECK(read_at<bof3::u16>(state.data(), kScriptCursorOffset) == 1u);

    write_at<bof3::u16>(state.data(), kScriptCursorOffset, 2u);
    run_sound_opcode(state.data(), stream.data(), ctx);
    CHECK(g_last_bgm == 0x11);
    CHECK(read_at<bof3::u16>(state.data(), kScriptCursorOffset) == 3u);

    write_at<bof3::u16>(state.data(), kScriptCursorOffset, 4u);
    run_sound_opcode(state.data(), stream.data(), ctx);
    CHECK(g_last_seq_sum == 0x83);
    CHECK(read_at<bof3::u16>(state.data(), kScriptCursorOffset) == 7u);

    write_at<bof3::u16>(state.data(), kScriptCursorOffset, 8u);
    run_sound_opcode(state.data(), stream.data(), ctx);
    CHECK(g_last_cue == 0x10B);
    CHECK(read_at<bof3::u16>(state.data(), kScriptCursorOffset) == 11u);
}

TEST_CASE("domain::actor: turn, route, examine probe, tint, scroll, and LP64 offsets") {
    reset_state();
    CHECK(kActorStride == 0xA8u);
    CHECK(kScratchSelfOffset == 0x48u);
    CHECK(kActorArgs0Offset == 0x18u);
    CHECK(kActorArgs1Offset == 0x1Cu);
    CHECK(kPartyMemberCharIdOffset == 0x89u);

    std::array<bof3::u8, kActorStride> self{};
    std::array<bof3::u8, kActorStride> entity{};
    std::array<FacingOffset32, 8> offsets{};
    offsets[2] = FacingOffset32{.x = 0x10000, .y = 0};
    write_at<bof3::u8>(entity.data(), kActorDirectionOffset, 2u);
    CHECK(is_ahead_occupied(
              self.data(), entity.data(), offsets.data(), [](bof3::i32, bof3::i32, bof3::i32) { return -1; },
              [](bof3::i32 x, bof3::i32, bof3::i32) { return x == 0x10000 ? 0 : -1; }) == 1);

    write_at<bof3::u8>(self.data(), kActorDirectionOffset, 0u);
    write_at<bof3::u8>(self.data(), kActorVarsOffset, 5u);
    write_at<bof3::u8>(self.data(), kActorTimerOffset, 10u);
    write_at<bof3::u8>(entity.data(), kActorTargetDirOffset, 0u);
    step_actor_turn(
        self.data(), entity.data(), [](bof3::u8*) { return 0; },
        [](bof3::u8*, bof3::u8 dir) {
            ++g_route_calls;
            g_last_route = dir;
        });
    CHECK(g_route_calls == 1);
    CHECK(g_last_route == 0u);
    CHECK(read_at<bof3::u8>(self.data(), kActorModeOffset) == 5u);
    CHECK(read_at<bof3::u8>(self.data(), kActorCounterOffset) == 5u);

    const std::array<bof3::u8, 4> scratch{9u, 1u, 0u, 0u};
    request_actor_route(self.data(), 0u, 1u, scratch.data(), [](bof3::u8 r) { g_last_route = r; });
    CHECK(g_last_route == 9u);
    CHECK(read_at<bof3::u8>(self.data(), kActorMirrorOffset) == 1u);

    std::array<bof3::u8, kActorStride> current{};
    write_at<bof3::u16>(current.data(), kActorScriptCursorOffset, 5u);
    start_tint_lighten(self.data(), current.data(),
                       [](bof3::u8*, bof3::i32, bof3::i32, bof3::i32, bof3::i32) { return bof3::u8{4u}; });
    CHECK(read_at<bof3::u8>(current.data(), kActorFadeSlotOffset) == 4u);
    CHECK(read_at<bof3::i8>(self.data(), kActorTintROffset) == -0x40);
    write_at<bof3::i8>(self.data(), kActorTintROffset, -0x7C);
    write_at<bof3::i8>(self.data(), kActorTintGOffset, -0x7C);
    write_at<bof3::i8>(self.data(), kActorTintBOffset, -0x7C);
    step_tint_lighten(self.data(), current.data(), [](bof3::u8 slot) { g_free_fade_slot = slot; });
    CHECK(g_free_fade_slot == 4);
    CHECK((read_at<bof3::u8>(self.data(), kActorFlagsOffset) & kActorFlagHidden) != 0u);

    write_at<bof3::u8>(self.data(), kActorCounterOffset, 1u);
    write_at<bof3::u8>(self.data(), kActorParamOffset, 0u);
    write_at<bof3::i16>(self.data(), kActorPosZIntOffset, 10);
    const std::array<bof3::u8, 8> route_entry{};
    const std::array<bof3::u8, 4> speed_scale{1u, 2u, 4u, 8u};
    CHECK(step_actor_scroll(
              self.data(), route_entry.data(), 0, 0u, 12, 0x20000, 0x30000, speed_scale.data(),
              [](bof3::i32, bof3::i32) { return 20; }, [](bof3::i32 h) { g_scroll_adv = h; }) == 0);
    CHECK(g_scroll_adv == 20);
    CHECK(read_at<bof3::i32>(self.data(), kActorPosXOffset) == 0x20000);
}

TEST_CASE("domain::actor: search spot and attached spawn record parsing") {
    reset_state();
    std::array<bof3::u8, 0x80> scratch{};
    std::array<bof3::u8, kActorFieldCount * kActorStride> actors{};
    std::array<bof3::u8, 4 * kActorStride> party{};
    std::array<bof3::u8, 0x80> area_load{};
    std::array<bof3::u8, 32> search_flags{};
    search_flags[0] = 0x01u;
    bof3::u8* current = nullptr;

    const SpawnContext ctx{
        .scratchpad = scratch.data(),
        .actors = actors.data(),
        .party_actors = party.data(),
        .current_actor = &current,
        .area_load = area_load.data(),
        .search_spot_flags = search_flags.data(),
        .set_self = [](bof3::u8* p) { g_fake_self = p; },
        .reset_motion = []() {},
        .init_scratchpad = [](bof3::u8*) {},
        .ramp_clear = [](bof3::i32) {},
        .height_sample = [](bof3::i32, bof3::i32) { return 42; },
        .set_option_flags = [](const bof3::u8*) {},
        .set_cell_code = [](bof3::i32, bof3::i32, bof3::i32) { ++g_cell_writes; },
        .scene_select = [](bof3::i32) { return 0; },
        .script_select = [](bof3::i32 s) { g_script_sel = s; },
        .start_facing_script = []() { ++g_facing_calls; },
    };

    const std::array<bof3::u8, 16> spot{0x23u, 0x00u, 0x05u, 0x82u, 0u, 4u, 0u, 6u, 0u, 0x12u, 0x34u, 0u, 0u};
    spawn_search_spot(spot.data(), ctx);
    CHECK(g_cell_writes == 1);
    CHECK(g_script_sel == 1);
    CHECK(read_at<bof3::i16>(scratch.data(), kScratchHalf0Offset) == 1);
    CHECK(read_at<bof3::u32>(actors.data(), kActorArgs0Offset) == 0x1234u);

    std::array<bof3::u8, 20> attached{};
    attached[0] = 0x14u;
    attached[3] = 5u;
    attached[4] = 7u;
    attached[16] = 0xAAu;
    attached[17] = 0xBBu;
    spawn_attached_fixed_flags(attached.data(), ctx);
    CHECK(g_facing_calls == 1);
    CHECK(read_at<bof3::i16>(scratch.data(), kScratchHalf0Offset) == 2);
    const bof3::u8* slot1 = actors.data() + kActorStride;
    CHECK(read_at<bof3::u16>(slot1, kActorHalfWidthOffset) == 5u);
    CHECK(read_at<bof3::u16>(slot1, kActorHalfHeightOffset) == 7u);
    CHECK(read_at<bof3::u32>(slot1, kActorArgs0Offset) == 0xAAu);
    CHECK(read_at<bof3::u32>(slot1, kActorArgs1Offset) == 0xBBu);
}
