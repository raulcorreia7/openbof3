#include <bof3/ui_message_ops.hpp>

#include <array>
#include <cstring>
#include <doctest/doctest.h>

namespace {

using bof3::i16;
using bof3::i8;
using bof3::u16;
using bof3::u32;
using bof3::u8;
using namespace bof3::ui_message_ops;

TEST_CASE("ui_message_ops close_panel and open_choice update state and panel tasks") {
    static u32 last_panel = 99u;
    static u32 last_mode = 99u;
    std::array<u8, 0x40> msg{};
    std::array<u8, 2 * kPanelTaskStride> panels{};

    msg[kMessageSelectionIndexOffset] = 3u;
    msg[kMessageStepOffset] = 1u;
    close_panel(msg.data(), panels.data(), [](u32 panel, u32 mode) {
        last_panel = panel;
        last_mode = mode;
    });
    CHECK(last_panel == 1u);
    CHECK(last_mode == 0u);
    CHECK(msg[kMessageSelectionIndexOffset] == 0u);
    CHECK(msg[kMessageStepOffset] == 2u);
    CHECK(panels[kPanelTaskStride + kPanelModeOffset] == 2u);

    msg[kMessageSelectionIndexOffset] = 2u;
    open_choice(msg.data(), panels.data(), [](u32 panel, u32 mode) {
        last_panel = panel;
        last_mode = mode;
    });
    CHECK(msg[kMessageSelectionIndexOffset] == 0u);
    CHECK(msg[kMessageStepOffset] == 3u);
    CHECK((read_u16(msg.data() + kMessageFlagsOffset) & kFrontendFlagSelection) != 0u);
    CHECK(panels[kPanelTaskStride + kPanelModeOffset] == 1u);
    CHECK(panels[kPanelStateOffset] == 3u);
}

TEST_CASE("ui_message_ops end_after_choice, next_choice, prev_choice, timers") {
    std::array<u8, 0x40> msg{};
    std::array<u8, 2 * kPanelTaskStride> panels{};

    panels[kPanelTaskStride + kPanelStateOffset] = 2u;
    end_after_choice(msg.data(), panels.data());
    CHECK(msg[kMessageStateOffset] == 0u);

    panels[kPanelTaskStride + kPanelStateOffset] = kPanelStateClosed;
    end_after_choice(msg.data(), panels.data());
    CHECK(panels[kPanelStateOffset] == kPanelStateClosed);
    CHECK(msg[kMessageStateOffset] == 2u);
    CHECK(msg[kMessageStepOffset] == 1u);
    CHECK((read_u16(msg.data() + kMessageFlagsOffset) & kFrontendFlagModeLatch) != 0u);

    msg[kMessageChoiceBobOffset] = 0u;
    msg[kMessageChoiceStepOffset] = 0u;
    next_choice(msg.data());
    CHECK(static_cast<i8>(msg[kMessageChoiceBobOffset]) == -2);
    next_choice(msg.data());
    CHECK(msg[kMessageChoiceStepOffset] == 1u);

    msg[kMessageChoiceBobOffset] = 0u;
    prev_choice(msg.data());
    CHECK(static_cast<i8>(msg[kMessageChoiceBobOffset]) == 2);
    prev_choice(msg.data());
    CHECK(msg[kMessageChoiceStepOffset] == 0u);

    msg[kMessageStateOffset] = 3u;
    msg[kMessageCountOffset] = 2u;
    tick_choice_timer(msg.data());
    CHECK(msg[kMessageCountOffset] == 1u);
    CHECK(msg[kMessageStateOffset] == 3u);
    tick_choice_timer(msg.data());
    CHECK(msg[kMessageCountOffset] == 0u);
    CHECK(msg[kMessageStateOffset] == 0u);

    msg[kMessageStepOffset] = 0u;
    write_u16(msg.data() + kMessageFlagsOffset, 0u);
    panels[kPanelStateOffset] = 1u;
    tick_box_end(msg.data(), panels.data());
    CHECK(msg[kMessageCountOffset] == 0xFFu);
    CHECK(msg[kMessageStepOffset] == 1u);
    CHECK(panels[kPanelStateOffset] == 2u);
    CHECK((read_u16(msg.data() + kMessageFlagsOffset) & kFrontendFlagSelection) != 0u);
}

TEST_CASE("ui_message_ops update_choice and update_layout") {
    static int hit = 0;
    std::array<u8, 0x40> msg{};
    std::array<u8, 2 * kPanelTaskStride> panels{};

    msg[kMessageChoiceModeOffset] = 1u;
    msg[kMessageChoiceStepOffset] = 0u;
    write_u16(msg.data() + kMessageChoiceTimerOffset, 1u);
    update_choice(msg.data(), []() { hit = 1; }, []() { hit = 2; });
    CHECK(hit == 1);
    CHECK(read_u16(msg.data() + kMessageChoiceTimerOffset) == 0u);
    CHECK(msg[kMessageChoiceModeOffset] == 0u);

    msg[kMessageChoiceModeOffset] = 1u;
    msg[kMessageChoiceStepOffset] = 1u;
    write_u16(msg.data() + kMessageChoiceTimerOffset, 0xFFFFu);
    update_choice(msg.data(), []() { hit = 1; }, []() { hit = 2; });
    CHECK(hit == 2);
    CHECK(read_u16(msg.data() + kMessageChoiceTimerOffset) == 0xFFFFu);
    CHECK(msg[kMessageChoiceModeOffset] == 1u);

    static int order = 0;
    static int draw_called = 0;
    order = 0;
    draw_called = 0;
    write_i16(panels.data() + kPanelPosXOffset, 32);
    write_i16(panels.data() + kPanelPosYOffset, -16);
    write_u16(msg.data() + kMessageFlagsOffset, 0u);
    const bof3::i32 keep_running = update_layout(
        msg.data(), panels.data(),
        []() { CHECK(order++ == 0); },
        []() { CHECK(order++ == 1); },
        []() { draw_called = 1; });
    CHECK(read_i16(msg.data() + kMessageOriginXOffset) == 12);
    CHECK(read_i16(msg.data() + kMessageOriginYOffset) == 5);
    CHECK(draw_called == 1);
    CHECK(keep_running == 1);

    write_u16(msg.data() + kMessageFlagsOffset, kFrontendFlagSelection | kFrontendFlagConfirm);
    draw_called = 0;
    const bof3::i32 done = update_layout(msg.data(), panels.data(), []() {}, []() {}, []() { draw_called = 1; });
    CHECK(draw_called == 0);
    CHECK(done == 0);
}

TEST_CASE("ui_message_ops dispatch_answer_step and update_step_close_choice preserve hooks") {
    static int step_hit = -1;
    static int fallback_hit = -1;
    static CallbackFn step_table[4]{
        []() { step_hit = 0; },
        []() { step_hit = 1; },
        []() { step_hit = 2; },
        []() { step_hit = 3; },
    };
    static std::array<u8, 0x80> area_load{};
    static u8* loads[1]{area_load.data()};
    write_ptr(area_load.data() + kAreaLoadStepsOffset, reinterpret_cast<u8*>(step_table));

    std::array<u8, 0x40> msg{};
    std::array<u8, 2 * kPanelTaskStride> panels{};
    std::array<u8, 4> game_area{};

    msg[kMessageStepIdOffset] = 2u;
    msg[kMessageSelectionIndexOffset] = 1u;
    msg[kMessageLastRowOffset] = 3u;
    msg[kMessageStepOffset] = 4u;
    write_u16(msg.data() + kMessageRequestOffset, 0x0010u);

    dispatch_answer_step(
        msg.data(), panels.data(), game_area.data(),
        [](i8 sel, u8 id, i8 last) -> i8 {
            CHECK(sel == 1);
            CHECK(id == 2u);
            CHECK(last == 3);
            return 2;
        },
        []() -> u8* const* { return loads; },
        []() { fallback_hit = 1; });
    CHECK(msg[kMessageSelectionIndexOffset] == 2u);
    CHECK(step_hit == 2);
    CHECK(fallback_hit == -1);
    CHECK(panels[kPanelTaskStride + kPanelStateOffset] == 3u);
    CHECK(panels[kPanelStateOffset] == 1u);
    CHECK(msg[kMessageStepOffset] == 5u);
    CHECK(msg[kMessagePhaseOffset] == 0u);

    msg[kMessageStepIdOffset] = 0x85u;
    write_u16(msg.data() + kMessageRequestOffset, kMessageNone);
    dispatch_answer_step(
        msg.data(), panels.data(), game_area.data(),
        [](i8 sel, u8, i8) -> i8 { return sel; },
        []() -> u8* const* { return loads; },
        []() { fallback_hit = 9; });
    CHECK(fallback_hit == 9);
    CHECK(msg[kMessageStepOffset] == 7u);

    msg[kMessageStepIdOffset] = 1u;
    msg[kMessagePhaseOffset] = 3u;
    update_step_close_choice(
        msg.data(), panels.data(), game_area.data(),
        [](i8 sel, u8, i8) -> i8 { return sel; },
        []() -> u8* const* { return loads; },
        []() {});
    CHECK(step_hit == 1);
    CHECK(msg[kMessageStepOffset] == 8u);
    CHECK(msg[kMessagePhaseOffset] == 0u);
    CHECK(panels[kPanelTaskStride + kPanelStateOffset] == 3u);
}

TEST_CASE("ui_message_ops wait_end_input, confirm_when_closed, update_end and reset_message") {
    std::array<u8, 0x40> msg{};
    std::array<u8, 2 * kPanelTaskStride> panels{};
    std::array<u8, 8> pad{};

    write_u16(pad.data() + kPadPressedOffset, 0x0001u);
    wait_end_input(msg.data(), panels.data(), pad.data());
    CHECK(panels[kPanelStateOffset] == 1u);
    CHECK(msg[kMessageStepOffset] == 1u);
    CHECK((read_u16(msg.data() + kMessageFlagsOffset) & kFrontendFlagSelection) != 0u);

    panels[kPanelStateOffset] = kPanelStateClosed;
    confirm_when_closed(msg.data(), panels.data());
    CHECK((read_u16(msg.data() + kMessageFlagsOffset) & kFrontendFlagConfirm) != 0u);

    static int which = -1;
    msg[kMessageStepOffset] = 0u;
    update_end(msg.data(), []() { which = 0; }, []() { which = 1; });
    CHECK(which == 0);
    msg[kMessageStepOffset] = 1u;
    update_end(msg.data(), []() { which = 0; }, []() { which = 1; });
    CHECK(which == 1);

    std::array<u8, 4> script{kStringBox, 0x03u, 0xAAu, 0u};
    write_ptr(msg.data() + kMessageCursorOffset, script.data());
    write_u16(msg.data() + kMessageFlagsOffset, kFrontendFlagAdvanceRequest | kFrontendFlagConfirm);
    msg[kMessageStateOffset] = 5u;
    msg[kMessageCountOffset] = 9u;
    reset_message(msg.data(), panels.data(), [](u32 panel, u32 mode) {
        CHECK(panel == 0u);
        CHECK(mode == 0u);
    });
    CHECK(read_u16(msg.data() + kMessageFlagsOffset) == kFrontendFlagAdvanceRequest);
    CHECK(msg[kMessageStateOffset] == 0u);
    CHECK(msg[kMessagePanelPlacementOffset] == 0x03u);
    CHECK(read_ptr(msg.data() + kMessageCursorOffset) == script.data() + 2);
    CHECK(msg[kMessageCountOffset] == 0u);
    CHECK(panels[kPanelLayerOffset] == 2u);
}

} // namespace
