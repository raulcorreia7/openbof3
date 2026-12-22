#include <bof3/domain/field/area_triggers.hpp>
#include <bof3/domain/state/palette_fade.hpp>
#include <bof3/domain/state/record_io.hpp>
#include <bof3/domain/state/scenario_dispatch.hpp>
#include <bof3/domain/state/scene_entries.hpp>
#include <bof3/domain/state/scene_events.hpp>

#include <array>
#include <doctest/doctest.h>

namespace {

using namespace bof3::domain::field;
using namespace bof3::domain::state;

bof3::i32 g_freed_slot = -1;
bof3::i32 g_area_id = -1;
bof3::i32 g_area_flags = -1;
bof3::i32 g_msg_id = -1;
bof3::i32 g_script_active = 0;
bof3::i32 g_cleared_flags = 0;
bof3::i32 g_action_char = -1;

void reset_stubs() {
    g_freed_slot = -1;
    g_area_id = -1;
    g_area_flags = -1;
    g_msg_id = -1;
    g_script_active = 0;
    g_cleared_flags = 0;
    g_action_char = -1;
}

} // namespace

TEST_CASE("state_mode_ops: literal LP64 offsets and fade transitions") {
    CHECK(kFadeActorSlotOffset == 0xA3u);
    CHECK(kActorActionIndexOffset == 0xA4u);
    CHECK(kPaletteFadeStride == 0x10u);
    CHECK(kSaveSceneEventFlagsOffset == 0x650u);
    CHECK(kSaveReturnPointAreaIdOffset == 0x770u);
    CHECK(kAreaEntryMapLoading == 0x80);

    reset_stubs();
    std::array<bof3::u8, 0xA8> self{};
    std::array<bof3::u8, 0xA8> current{};
    std::array<bof3::u8, 0x200> fades{};

    write_at<bof3::u8>(self.data(), kFadeActorVars0Offset, 9u);
    write_at<bof3::u8>(self.data(), kFadeActorVars1Offset, 5u);
    write_at<bof3::u8>(current.data(), kFadeActorSlotOffset, 2u);
    write_at<bof3::u8>(current.data(), kFadeActorInteractionFlagsOffset, kActorInteractionFadeWhite | 0x10u);
    write_at<const void*>(fade_slot_ptr(fades.data(), 2u), kPaletteFadeTargetOffset, self.data());

    const VoidFn handlers[2] = {nullptr, nullptr};
    guard_and_dispatch_fade(self.data(), current.data(), fades.data(), kActorInteractionFadeWhite, handlers,
                            [](bof3::u8 s) { g_freed_slot = s; });
    CHECK(g_freed_slot == 2);
    CHECK(read_at<bof3::u8>(self.data(), kFadeActorModeOffset) == 9u);
    CHECK(read_at<bof3::u8>(self.data(), kFadeActorVars1Offset) == kFadeStepStart);
    CHECK(read_at<bof3::u8>(current.data(), kFadeActorInteractionFlagsOffset) == 0x10u);

    std::array<bof3::u8, 0x400> game{};
    write_at<bof3::u8>(game.data(), kGameLeaderCharIdOffset, 4u);
    write_at<bof3::u8>(self.data(), kFadeActorFlagsOffset, kActorFlagHidden);
    write_at<bof3::u8>(self.data(), kActionActorVars3Offset, 4u);
    write_at<bof3::u8>(current.data(), kActorActionIndexOffset, 0x7Fu);
    run_area_action(self.data(), current.data(), current.data(), game.data(), [](bof3::u8 id) { g_action_char = id; });
    CHECK(g_action_char == 4);
}

TEST_CASE("state_mode_ops: mine entry and fairy village entry state machines") {
    reset_stubs();
    std::array<bof3::u8, 0x10B0> save{};
    std::array<bof3::u8, 16> vars{};
    std::array<bof3::u8, 0x400> game{};
    std::array<bof3::u8, 16> area{};
    bof3::u8 request = 0u;
    const std::array<bof3::u8, 8> step_args = {0u, 0u, 4u, 4u, 0u, 0u, 0u, 0u};

    write_at<bof3::i8>(save.data(), kSaveSceneEventStepOffset, 3);
    write_at<bof3::u8>(save.data(), kSaveSceneEventSelectionOffset, 1u);
    write_at<bof3::u16>(save.data(), kMineEventTimerOffset, 1u);

    const MineEntryContext mctx{
        .save_data = save.data(),
        .script_vars = vars.data(),
        .game_request = &request,
        .step_args = step_args.data(),
        .set_script_active = []() { ++g_script_active; },
        .clear_script_active = []() { --g_script_active; },
        .setup_party = [](bof3::u8) {},
        .request_area_change =
            [](bof3::i32 id, bof3::i32, bof3::i32, bof3::i32 flags) {
                g_area_id = id;
                g_area_flags = flags;
            },
        .clear_flag = [](bof3::u8*, bof3::i32) { ++g_cleared_flags; },
    };
    scene_run_mine_entry(mctx);
    CHECK(g_area_id == kAreaDaunaMineBais);
    CHECK(g_area_flags == (kAreaEntryMapLoading | kFacingUp));
    CHECK(read_at<bof3::i8>(save.data(), kSaveSceneEventStepOffset) == 4);

    vars[3] = 0x31u;
    scene_run_mine_entry(mctx);
    CHECK(vars[3] == 0u);
    CHECK(g_cleared_flags == 2);
    CHECK(read_at<bof3::i8>(save.data(), kSaveSceneEventStepOffset) == 0);

    bof3::u16 walk_flags = 0u;
    write_at<bof3::i32>(game.data(), kGameMember0PosXOffset, 0x00120000);
    write_at<bof3::i32>(game.data(), kGameMember0PosYOffset, 0x00340000);
    write_at<bof3::u16>(area.data(), 0u, 99u);
    write_at<bof3::i8>(save.data(), kSaveSceneEventStepOffset, 2);
    request = 0u;

    const FairyEntryContext fctx{
        .save_data = save.data(),
        .game_state = game.data(),
        .game_area = area.data(),
        .game_request = &request,
        .area_walk_flags = &walk_flags,
        .set_script_active = []() { ++g_script_active; },
        .clear_script_active = []() { --g_script_active; },
        .item_count = [](bof3::i32, bof3::i32, bof3::i32) { return 1; },
        .start_message = [](bof3::i32 id) { g_msg_id = id; },
        .test_flag = [](const bof3::u8*, bof3::i32 bit) { return bit == 250 ? 1 : 0; },
        .request_area_change =
            [](bof3::i32 id, bof3::i32, bof3::i32, bof3::i32 flags) {
                g_area_id = id;
                g_area_flags = flags;
            },
    };
    world_map_run_fairy_entry(fctx);
    CHECK(g_area_id == 0xB4);
    CHECK(g_area_flags == kFacingDownRight);
    CHECK(read_at<bof3::u16>(save.data(), kSaveReturnPointAreaIdOffset) == 99u);
    CHECK((walk_flags & kAreaWalkEntryPending) != 0u);
    CHECK(read_at<bof3::i8>(save.data(), kSaveSceneEventStepOffset) == 0);
}
