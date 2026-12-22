#include <bof3/domain/ui/choice_motion.hpp>
#include <bof3/domain/ui/message_lifecycle.hpp>

#include <array>
#include <doctest/doctest.h>

namespace {

using bof3::i16;
using bof3::i8;
using bof3::u16;
using bof3::u32;
using bof3::u8;
using namespace bof3::domain::ui;

TEST_CASE("domain::ui close_message_panel and open_message_choice update state and panel tasks") {
    static u32 last_panel = 99u;
    static u32 last_mode = 99u;
    std::array<u8, 0x40> msg{};
    std::array<u8, 2 * kPanelTaskStride> panels{};

    msg[kMsgWinSelectionOffset] = 3u;
    msg[kMsgStepOffset] = 1u;
    close_message_panel(msg.data(), panels.data(), [](u32 panel, u32 mode) {
        last_panel = panel;
        last_mode = mode;
    });
    CHECK(last_panel == 1u);
    CHECK(last_mode == 0u);
    CHECK(msg[kMsgWinSelectionOffset] == 0u);
    CHECK(msg[kMsgStepOffset] == 2u);
    CHECK(panels[kPanelTaskStride + kPanelModeOffset] == 2u);

    msg[kMsgWinSelectionOffset] = 2u;
    open_message_choice(msg.data(), panels.data(), [](u32 panel, u32 mode) {
        last_panel = panel;
        last_mode = mode;
    });
    CHECK(msg[kMsgWinSelectionOffset] == 0u);
    CHECK(msg[kMsgStepOffset] == 3u);
    CHECK((read_at<u16>(msg.data(), kMsgFlagsOffset) & kFlagSelection) != 0u);
    CHECK(panels[kPanelTaskStride + kPanelModeOffset] == 1u);
    CHECK(panels[kPanelStateOffset] == static_cast<u8>(PanelState::Closing));
}

TEST_CASE("domain::ui end_message_after_choice, choice motion, and timers") {
    std::array<u8, 0x40> msg{};
    std::array<u8, 2 * kPanelTaskStride> panels{};
    constexpr auto closed = static_cast<u8>(PanelState::Closed);

    panels[kPanelTaskStride + kPanelStateOffset] = 2u;
    end_message_after_choice(msg.data(), panels.data());
    CHECK(msg[kMsgStateOffset] == 0u);

    panels[kPanelTaskStride + kPanelStateOffset] = closed;
    end_message_after_choice(msg.data(), panels.data());
    CHECK(panels[kPanelStateOffset] == closed);
    CHECK(msg[kMsgStateOffset] == 2u);
    CHECK(msg[kMsgStepOffset] == 1u);
    CHECK((read_at<u16>(msg.data(), kMsgFlagsOffset) & kFlagModeLatch) != 0u);

    msg[kMsgChoiceBobOffset] = 0u;
    msg[kMsgChoiceStepOffset] = 0u;
    step_choice_down(msg.data());
    CHECK(static_cast<i8>(msg[kMsgChoiceBobOffset]) == -2);
    step_choice_down(msg.data());
    CHECK(msg[kMsgChoiceStepOffset] == 1u);

    msg[kMsgChoiceBobOffset] = 0u;
    step_choice_up(msg.data());
    CHECK(static_cast<i8>(msg[kMsgChoiceBobOffset]) == 2);
    step_choice_up(msg.data());
    CHECK(msg[kMsgChoiceStepOffset] == 0u);

    msg[kMsgStateOffset] = 3u;
    msg[kMsgCountOffset] = 2u;
    tick_choice_timer(msg.data());
    CHECK(msg[kMsgCountOffset] == 1u);
    CHECK(msg[kMsgStateOffset] == 3u);
    tick_choice_timer(msg.data());
    CHECK(msg[kMsgCountOffset] == 0u);
    CHECK(msg[kMsgStateOffset] == 0u);

    msg[kMsgStepOffset] = 0u;
    write_at<u16>(msg.data(), kMsgFlagsOffset, 0u);
    panels[kPanelStateOffset] = 1u;
    tick_box_end(msg.data(), panels.data());
    CHECK(msg[kMsgCountOffset] == 0xFFu);
    CHECK(msg[kMsgStepOffset] == 1u);
    CHECK(panels[kPanelStateOffset] == 2u);
    CHECK((read_at<u16>(msg.data(), kMsgFlagsOffset) & kFlagSelection) != 0u);
}

TEST_CASE("domain::ui update_choice_motion and update_message_layout") {
    static int hit = 0;
    std::array<u8, 0x40> msg{};
    std::array<u8, 2 * kPanelTaskStride> panels{};

    msg[kMsgChoiceModeOffset] = 1u;
    msg[kMsgChoiceStepOffset] = 0u;
    write_at<u16>(msg.data(), kMsgChoiceTimerOffset, 1u);
    update_choice_motion(msg.data(), []() { hit = 1; }, []() { hit = 2; });
    CHECK(hit == 1);
    CHECK(read_at<u16>(msg.data(), kMsgChoiceTimerOffset) == 0u);
    CHECK(msg[kMsgChoiceModeOffset] == 0u);

    msg[kMsgChoiceModeOffset] = 1u;
    msg[kMsgChoiceStepOffset] = 1u;
    write_at<u16>(msg.data(), kMsgChoiceTimerOffset, kChoiceTimerDisabled);
    update_choice_motion(msg.data(), []() { hit = 1; }, []() { hit = 2; });
    CHECK(hit == 2);
    CHECK(read_at<u16>(msg.data(), kMsgChoiceTimerOffset) == kChoiceTimerDisabled);
    CHECK(msg[kMsgChoiceModeOffset] == 1u);

    static int order = 0;
    static int draw_called = 0;
    order = 0;
    draw_called = 0;
    write_at<i16>(panels.data(), kPanelPosXOffset, 32);
    write_at<i16>(panels.data(), kPanelPosYOffset, -16);
    write_at<u16>(msg.data(), kMsgFlagsOffset, 0u);
    const bof3::i32 keep_running = update_message_layout(
        msg.data(), panels.data(), []() { CHECK(order++ == 0); }, []() { CHECK(order++ == 1); },
        []() { draw_called = 1; });
    CHECK(read_at<i16>(msg.data(), kMsgOriginXOffset) == 12);
    CHECK(read_at<i16>(msg.data(), kMsgOriginYOffset) == 5);
    CHECK(draw_called == 1);
    CHECK(keep_running == 1);

    write_at<u16>(msg.data(), kMsgFlagsOffset, kFlagSelection | kFlagConfirm);
    draw_called = 0;
    const bof3::i32 done =
        update_message_layout(msg.data(), panels.data(), []() {}, []() {}, []() { draw_called = 1; });
    CHECK(draw_called == 0);
    CHECK(done == 0);
}

TEST_CASE("domain::ui dispatch_answer_step and close_choice_after_step preserve hooks") {
    static int step_hit = -1;
    static int fallback_hit = -1;
    static VoidCallback step_table[4]{
        []() { step_hit = 0; },
        []() { step_hit = 1; },
        []() { step_hit = 2; },
        []() { step_hit = 3; },
    };
    static std::array<u8, 0x80> area_load{};
    static u8* loads[1]{area_load.data()};
    write_at<u8*>(area_load.data(), kAreaLoadStepsOffset, reinterpret_cast<u8*>(step_table));

    std::array<u8, 0x40> msg{};
    std::array<u8, 2 * kPanelTaskStride> panels{};
    std::array<u8, 4> game_area{};

    msg[kMsgStepIdOffset] = 2u;
    msg[kMsgWinSelectionOffset] = 1u;
    msg[kMsgWinLastRowOffset] = 3u;
    msg[kMsgStepOffset] = 4u;
    write_at<u16>(msg.data(), kMsgRequestOffset, 0x0010u);

    dispatch_answer_step(
        msg.data(), panels.data(), game_area.data(),
        [](i8 sel, u8 id, i8 last) -> i8 {
            CHECK(sel == 1);
            CHECK(id == 2u);
            CHECK(last == 3);
            return 2;
        },
        []() -> u8* const* { return loads; }, []() { fallback_hit = 1; });
    CHECK(msg[kMsgWinSelectionOffset] == 2u);
    CHECK(step_hit == 2);
    CHECK(fallback_hit == -1);
    CHECK(panels[kPanelTaskStride + kPanelStateOffset] == 3u);
    CHECK(panels[kPanelStateOffset] == 1u);
    CHECK(msg[kMsgStepOffset] == 5u);
    CHECK(msg[kMsgPhaseOffset] == 0u);

    msg[kMsgStepIdOffset] = 0x85u;
    write_at<u16>(msg.data(), kMsgRequestOffset, kMessageNone);
    dispatch_answer_step(
        msg.data(), panels.data(), game_area.data(), [](i8 sel, u8, i8) -> i8 { return sel; },
        []() -> u8* const* { return loads; }, []() { fallback_hit = 9; });
    CHECK(fallback_hit == 9);
    CHECK(msg[kMsgStepOffset] == 7u);

    msg[kMsgStepIdOffset] = 1u;
    msg[kMsgPhaseOffset] = 3u;
    close_choice_after_step(
        msg.data(), panels.data(), game_area.data(), [](i8 sel, u8, i8) -> i8 { return sel; },
        []() -> u8* const* { return loads; }, []() {});
    CHECK(step_hit == 1);
    CHECK(msg[kMsgStepOffset] == 8u);
    CHECK(msg[kMsgPhaseOffset] == 0u);
    CHECK(panels[kPanelTaskStride + kPanelStateOffset] == 3u);
}

TEST_CASE("domain::ui wait_message_end_input, confirm_message_closed, update_message_end and reset_message") {
    std::array<u8, 0x40> msg{};
    std::array<u8, 2 * kPanelTaskStride> panels{};
    std::array<u8, 8> pad{};

    write_at<u16>(pad.data(), kPadPressedOffset, 0x0001u);
    wait_message_end_input(msg.data(), panels.data(), pad.data());
    CHECK(panels[kPanelStateOffset] == 1u);
    CHECK(msg[kMsgStepOffset] == 1u);
    CHECK((read_at<u16>(msg.data(), kMsgFlagsOffset) & kFlagSelection) != 0u);

    panels[kPanelStateOffset] = static_cast<u8>(PanelState::Closed);
    confirm_message_closed(msg.data(), panels.data());
    CHECK((read_at<u16>(msg.data(), kMsgFlagsOffset) & kFlagConfirm) != 0u);

    static int which = -1;
    msg[kMsgStepOffset] = 0u;
    update_message_end(msg.data(), []() { which = 0; }, []() { which = 1; });
    CHECK(which == 0);
    msg[kMsgStepOffset] = 1u;
    update_message_end(msg.data(), []() { which = 0; }, []() { which = 1; });
    CHECK(which == 1);

    std::array<u8, 4> script{kStringBox, 0x03u, 0xAAu, 0u};
    write_at<u8*>(msg.data(), kMsgCursorOffset, script.data());
    write_at<u16>(msg.data(), kMsgFlagsOffset, kFlagAdvanceRequest | kFlagConfirm);
    msg[kMsgStateOffset] = 5u;
    msg[kMsgCountOffset] = 9u;
    reset_message(msg.data(), panels.data(), [](u32 panel, u32 mode) {
        CHECK(panel == 0u);
        CHECK(mode == 0u);
    });
    CHECK(read_at<u16>(msg.data(), kMsgFlagsOffset) == kFlagAdvanceRequest);
    CHECK(msg[kMsgStateOffset] == 0u);
    CHECK(msg[kMsgPanelPlacementOffset] == 0x03u);
    CHECK(read_at<u8*>(msg.data(), kMsgCursorOffset) == script.data() + 2);
    CHECK(msg[kMsgCountOffset] == 0u);
    CHECK(panels[kPanelLayerOffset] == 2u);
}

} // namespace
