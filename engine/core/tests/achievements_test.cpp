#include <engine/core/achievements.hpp>

#include <array>
#include <doctest/doctest.h>

using namespace engine::core;

namespace {

constexpr std::array<AchievementsState, 6> kAllStates = {
    AchievementsState::Disabled, AchievementsState::Offline, AchievementsState::LoggingIn,
    AchievementsState::Ready,    AchievementsState::Active,  AchievementsState::Error,
};

} // namespace

TEST_CASE("achievements_state_machine_matrix") {
    AchievementsStateMachine fsm;
    CHECK(fsm.state() == AchievementsState::Disabled);
    CHECK(fsm.transition_count() == 0U);
    CHECK(achievements_state_name(fsm.state()) == "Disabled");

    // Disabled cannot jump directly to Ready or Active.
    CHECK_FALSE(fsm.can_transition(AchievementsState::Ready));
    CHECK_FALSE(fsm.can_transition(AchievementsState::Active));
    CHECK_FALSE(fsm.transition_to(AchievementsState::Active).has_value());
    CHECK(fsm.state() == AchievementsState::Disabled);
    CHECK(fsm.transition_count() == 0U);

    // Legal path: Disabled -> LoggingIn -> Ready -> Active -> Ready.
    REQUIRE(fsm.transition_to(AchievementsState::LoggingIn).has_value());
    REQUIRE(fsm.transition_to(AchievementsState::Ready).has_value());
    REQUIRE(fsm.transition_to(AchievementsState::Active).has_value());
    CHECK(fsm.transition_count() == 3U);

    // Idempotent transition leaves transition_count unchanged.
    REQUIRE(fsm.transition_to(AchievementsState::Active).has_value());
    CHECK(fsm.transition_count() == 3U);

    // Error captures reason and clears it on recovery; Error cannot jump straight to Ready/Active.
    REQUIRE(fsm.transition_to(AchievementsState::Error, "network timeout").has_value());
    CHECK(fsm.last_error() == "network timeout");
    CHECK_FALSE(fsm.transition_to(AchievementsState::Ready).has_value());
    CHECK_FALSE(fsm.transition_to(AchievementsState::Active).has_value());
    REQUIRE(fsm.transition_to(AchievementsState::Offline).has_value());
    CHECK(fsm.last_error().empty());

    // Offline -> Ready -> Active is legal, while Offline -> Active is rejected.
    CHECK_FALSE(fsm.can_transition(AchievementsState::Active));
    REQUIRE(fsm.transition_to(AchievementsState::Ready).has_value());
    CHECK(fsm.can_transition(AchievementsState::Active));

    for (const AchievementsState s : kAllStates) {
        CHECK(is_valid_achievements_transition(s, s));
        CHECK_FALSE(achievements_state_name(s).empty());
    }
}

TEST_CASE("achievements_memory_peek_view") {
    const std::array<byte, 8> raw = {
        byte{0x78}, byte{0x56}, byte{0x34}, byte{0x12}, byte{0xEF}, byte{0xCD}, byte{0xAB}, byte{0x90},
    };
    const MemoryPeekView span_view = MemoryPeekView::from_bytes(raw);
    CHECK(span_view.size() == 8U);
    CHECK_FALSE(span_view.empty());
    CHECK(span_view.peek_byte(0U) == Opt<u8>{0x78U});
    CHECK_FALSE(span_view.peek_byte(8U).has_value());
    CHECK(span_view.read_le<u16>(0U) == Opt<u16>{0x5678U});
    CHECK(span_view.read_le<u32>(0U) == Opt<u32>{0x12345678U});
    CHECK(span_view.read_le<u64>(0U) == Opt<u64>{0x90ABCDEF12345678ULL});
    CHECK_FALSE(span_view.read_le<u32>(6U).has_value());

    std::array<byte, 4> clipped{};
    CHECK(span_view.peek(6U, clipped) == 2U);
    CHECK(clipped[0] == byte{0xAB});
    CHECK(clipped[1] == byte{0x90});

    // Callback-backed sparse reader.
    const MemoryPeekView sparse = MemoryPeekView::from_reader(0x1000ULL, [](u64 addr, MutByteSpan out) -> usize {
        for (usize i = 0; i < out.size(); ++i) {
            out[i] = static_cast<byte>((addr + i) & 0xFFU);
        }
        return out.size();
    });
    CHECK(sparse.peek_byte(0x0123ULL) == Opt<u8>{0x23U});
    CHECK(sparse.read_le<u16>(0x0123ULL) == Opt<u16>{0x2423U});
    CHECK_FALSE(sparse.read_le<u32>(0x0FFEULL).has_value());

    const MemoryPeekView empty_view;
    CHECK(empty_view.empty());
    CHECK_FALSE(empty_view.peek_byte(0U).has_value());
}

TEST_CASE("achievements_null_host_lifecycle_and_hardcore_gate") {
    NullAchievementsHost host;
    CHECK(host.state() == IAchievementsHost::State::Disabled);
    CHECK_FALSE(host.load_game({.content_hash = "abc", .title = "Test", .content_id = 1U}).has_value());

    REQUIRE(host.transition_to(IAchievementsHost::State::Offline).has_value());
    REQUIRE(host.transition_to(IAchievementsHost::State::Ready).has_value());
    REQUIRE(host.load_game({.content_hash = "deadbeef", .title = "Sample", .content_id = 42U}).has_value());
    CHECK(host.state() == IAchievementsHost::State::Active);
    CHECK(host.identity().content_id == 42U);

    host.poll_frame(1.0 / 60.0);
    CHECK(host.frame_count() == 1U);

    HardcoreBlockReason active_reason = HardcoreBlockReason::None;
    host.set_hardcore_requested(true);
    host.set_hardcore_gate([&]() {
        if (active_reason == HardcoreBlockReason::None) {
            return HardcoreStatus{.allowed = true, .reason = HardcoreBlockReason::None, .detail = {}};
        }
        return HardcoreStatus{.allowed = false, .reason = active_reason, .detail = "blocked"};
    });
    CHECK(host.is_hardcore_effective());

    std::vector<AchievementAward> observed;
    host.set_unlock_callback([&](const AchievementAward& award) { observed.push_back(award); });

    CHECK(host.record_unlock({.id = 1U, .title = "First", .description = "d", .points = 10U, .hardcore = true}));
    CHECK_FALSE(host.record_unlock({.id = 1U, .title = "Dup", .description = "d", .points = 10U, .hardcore = true}));
    REQUIRE(host.unlocked_awards().size() == 1U);
    CHECK(host.unlocked_awards()[0].hardcore);
    REQUIRE(observed.size() == 1U);

    active_reason = HardcoreBlockReason::CheatsEnabled;
    CHECK_FALSE(host.is_hardcore_effective());
    CHECK(host.record_unlock({.id = 2U, .title = "Second", .description = "d", .points = 5U, .hardcore = true}));
    REQUIRE(host.unlocked_awards().size() == 2U);
    CHECK_FALSE(host.unlocked_awards()[1].hardcore);

    active_reason = HardcoreBlockReason::SavestateLoaded;
    CHECK(host.evaluate_hardcore_gate().reason == HardcoreBlockReason::SavestateLoaded);

    host.unload_game();
    CHECK(host.state() == IAchievementsHost::State::Ready);
    CHECK(host.unlocked_awards().empty());
    CHECK_FALSE(
        host.record_unlock({.id = 3U, .title = "Inactive", .description = "d", .points = 1U, .hardcore = false}));
}
