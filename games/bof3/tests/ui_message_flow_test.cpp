#include <bof3/ui_message_flow.hpp>

#include <array>
#include <doctest/doctest.h>

namespace {

using bof3::u16;
using bof3::u8;
using namespace bof3::message_flow;

TEST_CASE("ui_message_flow dispatch_choice_mode invokes handler selected by choice_mode byte") {
    static int hit = -1;
    const std::array<CallbackFn, kChoiceModeHandlerCount> handlers{
        []() { hit = 0; }, []() { hit = 1; }, []() { hit = 2; },
        []() { hit = 3; }, []() { hit = 4; }, []() { hit = 5; },
    };
    std::array<u8, 0x40> msg{};
    for (u8 i = 0u; i < kChoiceModeHandlerCount; ++i) {
        msg[kMessageChoiceModeOffset] = i;
        hit = -1;
        dispatch_choice_mode(handlers, msg.data());
        CHECK(hit == static_cast<int>(i));
    }
}

TEST_CASE("ui_message_flow dispatch_step rebases window step_id by 0x80") {
    static int hit = -1;
    std::array<CallbackFn, kStepHandlerCount> handlers{};
    handlers[0] = []() { hit = 100; };
    handlers[7] = []() { hit = 107; };
    handlers[15] = []() { hit = 115; };

    std::array<u8, 0x40> msg{};
    msg[kMessageWindowStepIdOffset] = 0x80u;
    dispatch_step(handlers, msg.data());
    CHECK(hit == 100);

    msg[kMessageWindowStepIdOffset] = 0x87u;
    dispatch_step(handlers, msg.data());
    CHECK(hit == 107);

    msg[kMessageWindowStepIdOffset] = 0x8Fu;
    dispatch_step(handlers, msg.data());
    CHECK(hit == 115);
}

TEST_CASE("ui_message_flow run_choice, run_scroll_choice and run_box_end dispatch by step") {
    static int hit = -1;
    const std::array<CallbackFn, kChoiceStateStepHandlerCount> choice_handlers{
        []() { hit = 0; }, []() { hit = 1; }, []() { hit = 2; }, []() { hit = 3; },
        []() { hit = 4; }, []() { hit = 5; }, []() { hit = 6; }, []() { hit = 7; },
    };
    const std::array<CallbackFn, kScrollStateStepHandlerCount> scroll_handlers{
        []() { hit = 10; }, []() { hit = 11; }, []() { hit = 12; },
        []() { hit = 13; }, []() { hit = 14; }, []() { hit = 15; },
    };

    std::array<u8, 0x40> msg{};
    msg[kMessageStepByteOffset] = 6u;
    run_choice(choice_handlers, msg.data());
    CHECK(hit == 6);

    msg[kMessageStepByteOffset] = 4u;
    run_scroll_choice(scroll_handlers, msg.data());
    CHECK(hit == 14);

    msg[kMessageStepByteOffset] = 0u;
    run_box_end([]() { hit = 20; }, []() { hit = 21; }, msg.data());
    CHECK(hit == 20);

    msg[kMessageStepByteOffset] = 1u;
    run_box_end([]() { hit = 20; }, []() { hit = 21; }, msg.data());
    CHECK(hit == 21);
}

TEST_CASE("ui_message_flow wait_choice_open and wait_choice_ready gate on panel task states") {
    std::array<u8, 2 * kPanelTaskStride> panels{};
    std::array<u8, 0x40> msg{};
    msg[kMessageStepByteOffset] = 3u;

    panels[kChoicePanelStateOffset] = 1u;
    wait_choice_open(panels.data(), msg.data());
    CHECK(msg[kMessageStepByteOffset] == 3u);

    panels[kChoicePanelStateOffset] = kPanelStateOpen;
    wait_choice_open(panels.data(), msg.data());
    CHECK(msg[kMessageStepByteOffset] == 4u);

    panels[kMessagePanelStateOffset] = 2u;
    wait_choice_ready(panels.data(), msg.data());
    CHECK(msg[kMessageStepByteOffset] == 4u);

    panels[kMessagePanelStateOffset] = kPanelStateClosed;
    wait_choice_ready(panels.data(), msg.data());
    CHECK(msg[kMessageStepByteOffset] == 5u);
}

TEST_CASE("ui_message_flow wait_choice_closed ends on MESSAGE_NONE or advances step") {
    std::array<u8, 2 * kPanelTaskStride> panels{};
    std::array<u8, 0x40> msg{};
    msg[kMessageStateByteOffset] = 1u;
    msg[kMessageStepByteOffset] = 4u;
    write_u16(msg.data() + kMessageFlagsOffset, 0x0010u);
    write_u16(msg.data() + kMessageRequestOffset, kMessageNone);

    panels[kChoicePanelStateOffset] = 2u;
    wait_choice_closed(panels.data(), msg.data());
    CHECK(msg[kMessageStateByteOffset] == 1u);
    CHECK(msg[kMessageStepByteOffset] == 4u);

    panels[kChoicePanelStateOffset] = kPanelStateClosed;
    write_u16(msg.data() + kMessageRequestOffset, 0x0042u);
    wait_choice_closed(panels.data(), msg.data());
    CHECK(msg[kMessageStateByteOffset] == 1u);
    CHECK(msg[kMessageStepByteOffset] == 5u);
    CHECK(read_u16(msg.data() + kMessageFlagsOffset) == 0x0010u);

    write_u16(msg.data() + kMessageRequestOffset, kMessageNone);
    wait_choice_closed(panels.data(), msg.data());
    CHECK(msg[kMessageStateByteOffset] == 2u);
    CHECK(msg[kMessageStepByteOffset] == 0u);
    CHECK(read_u16(msg.data() + kMessageFlagsOffset) == (0x0010u | kFrontendFlagModeLatch));
}

TEST_CASE("ui_message_flow restart_request and toggle_choice_window check panel 0 open") {
    static int calls = 0;
    static u8 seen_count = 0u;
    static u8* msg_ptr = nullptr;
    std::array<u8, 2 * kPanelTaskStride> panels{};
    std::array<u8, 0x40> msg{};
    msg_ptr = msg.data();
    calls = 0;

    msg[kMessageStepByteOffset] = 7u;
    msg[kMessageCountOffset] = 3u;
    write_u16(msg.data() + kMessageFlagsOffset, 0x0001u);

    panels[kMessagePanelStateOffset] = 1u;
    restart_request(panels.data(), msg.data(), []() {
        ++calls;
        seen_count = msg_ptr[kMessageCountOffset];
    });
    toggle_choice_window(panels.data(), msg.data());
    CHECK(calls == 0);
    CHECK(msg[kMessageCountOffset] == 3u);
    CHECK(msg[kMessageStepByteOffset] == 7u);
    CHECK(read_u16(msg.data() + kMessageFlagsOffset) == 0x0001u);

    panels[kMessagePanelStateOffset] = kPanelStateOpen;
    restart_request(panels.data(), msg.data(), []() {
        ++calls;
        seen_count = msg_ptr[kMessageCountOffset];
        // Verify selection flag has not been toggled yet when start_request executes.
        CHECK(read_u16(msg_ptr + kMessageFlagsOffset) == 0x0001u);
    });
    CHECK(calls == 1);
    CHECK(seen_count == kMessageRestartCount);
    CHECK(read_u16(msg.data() + kMessageFlagsOffset) == (0x0001u ^ kFrontendFlagSelection));

    toggle_choice_window(panels.data(), msg.data());
    CHECK(msg[kMessageStepByteOffset] == 0u);
    CHECK(read_u16(msg.data() + kMessageFlagsOffset) == 0x0001u);
}

} // namespace
