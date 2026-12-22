#include <bof3/message_dispatch.hpp>

#include <array>
#include <cstring>
#include <doctest/doctest.h>
#include <string_view>
#include <vector>

namespace {

using bof3::i8;
using bof3::u16;
using bof3::u32;
using bof3::u8;

TEST_CASE("message_dispatch request_message resolves handle, stores fields and resets") {
    static u8 sentinel = 0x5Au;
    static u32 seen_id = 0u;
    static std::vector<const char*> order;

    order.clear();
    std::array<u8, 0x40> msg_state{};
    bof3::message::request_message(
        msg_state.data(), static_cast<bof3::i32>(0x12345678u),
        [](u32 id) -> u8* {
            order.push_back("get");
            seen_id = id;
            return &sentinel;
        },
        []() { order.push_back("reset"); });

    REQUIRE(order.size() == 2u);
    CHECK(std::string_view(order[0]) == "get");
    CHECK(std::string_view(order[1]) == "reset");
    CHECK(seen_id == 0x5678u);

    u16 stored_req = 0u;
    u8* stored_entry = nullptr;
    u8* stored_cursor = nullptr;
    std::memcpy(&stored_req, msg_state.data() + bof3::message::kMessageRequestOffset, sizeof(u16));
    std::memcpy(static_cast<void*>(&stored_entry), msg_state.data() + bof3::message::kMessageEntryOffset, sizeof(u8*));
    std::memcpy(static_cast<void*>(&stored_cursor), msg_state.data() + bof3::message::kMessageCursorOffset,
                sizeof(u8*));
    CHECK(stored_req == 0x5678u);
    CHECK(stored_entry == &sentinel);
    CHECK(stored_cursor == &sentinel);
}

TEST_CASE("message_dispatch resume_script transitions only when panel task 0 state is 2") {
    std::array<u8, 8> panel{};
    std::array<u8, 8> msg_state{};
    msg_state[0] = 5u;

    panel[3] = 1u;
    bof3::message::resume_script(panel.data(), msg_state.data());
    CHECK(msg_state[0] == 5u);

    panel[3] = 2u;
    bof3::message::resume_script(panel.data(), msg_state.data());
    CHECK(msg_state[0] == 0u);
}

TEST_CASE("message_dispatch dispatch_state snapshots table before invoking selected handler") {
    static std::array<bof3::message::CallbackFn, 8> table{};
    static int invoked = -1;

    table = {
        []() { invoked = 0; }, []() { invoked = 1; }, []() { invoked = 2; }, []() { invoked = 3; },
        []() { invoked = 4; }, []() { invoked = 5; }, []() { invoked = 6; }, []() { invoked = 7; },
    };

    std::array<u8, 8> msg_state{};
    for (u8 state = 0u; state < 8u; ++state) {
        msg_state[0] = state;
        invoked = -1;
        bof3::message::dispatch_state(table, msg_state.data());
        CHECK(invoked == static_cast<int>(state));
    }
}

TEST_CASE("message_dispatch run_scenario indexes by scenario_id and low byte of handler_index") {
    static int hit = -1;
    std::array<bof3::message::CallbackFn, 3> sc0{
        []() { hit = 10; },
        []() { hit = 11; },
        []() { hit = 12; },
    };
    std::array<bof3::message::CallbackFn, 2> sc1{
        []() { hit = 20; },
        []() { hit = 21; },
    };
    const std::array<bof3::message::CallbackFn*, 2> scenarios{sc0.data(), sc1.data()};

    hit = -1;
    bof3::message::run_scenario(scenarios.data(), i8{0}, 0x102);
    CHECK(hit == 12);

    hit = -1;
    bof3::message::run_scenario(scenarios.data(), i8{1}, 0x201);
    CHECK(hit == 21);
}

} // namespace
