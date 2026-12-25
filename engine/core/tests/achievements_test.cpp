#include <engine/core/achievements.hpp>

#include <array>
#include <doctest/doctest.h>

using namespace core;

namespace {

constexpr std::array<AchievementsState, 6> kAllStates = {
    AchievementsState::Disabled, AchievementsState::Offline, AchievementsState::LoggingIn,
    AchievementsState::Ready,    AchievementsState::Active,  AchievementsState::Error,
};

} // namespace

TEST_CASE("achievements_state_machine_matrix") {
    AchievementsStateMachine fsm;
    CHECK(fsm.State() == AchievementsState::Disabled);
    CHECK(fsm.TransitionCount() == 0U);
    CHECK(AchievementsStateName(fsm.State()) == "Disabled");

    // Disabled cannot jump directly to Ready or Active.
    CHECK_FALSE(fsm.CanTransition(AchievementsState::Ready));
    CHECK_FALSE(fsm.CanTransition(AchievementsState::Active));
    CHECK_FALSE(fsm.TransitionTo(AchievementsState::Active).has_value());
    CHECK(fsm.State() == AchievementsState::Disabled);
    CHECK(fsm.TransitionCount() == 0U);

    // Legal path: Disabled -> LoggingIn -> Ready -> Active -> Ready.
    REQUIRE(fsm.TransitionTo(AchievementsState::LoggingIn).has_value());
    REQUIRE(fsm.TransitionTo(AchievementsState::Ready).has_value());
    REQUIRE(fsm.TransitionTo(AchievementsState::Active).has_value());
    CHECK(fsm.TransitionCount() == 3U);

    // Idempotent transition leaves transition_count unchanged.
    REQUIRE(fsm.TransitionTo(AchievementsState::Active).has_value());
    CHECK(fsm.TransitionCount() == 3U);

    // Error captures reason and clears it on recovery; Error cannot jump straight to Ready/Active.
    REQUIRE(fsm.TransitionTo(AchievementsState::Error, "network timeout").has_value());
    CHECK(fsm.LastError() == "network timeout");
    CHECK_FALSE(fsm.TransitionTo(AchievementsState::Ready).has_value());
    CHECK_FALSE(fsm.TransitionTo(AchievementsState::Active).has_value());
    REQUIRE(fsm.TransitionTo(AchievementsState::Offline).has_value());
    CHECK(fsm.LastError().empty());

    // Offline -> Ready -> Active is legal, while Offline -> Active is rejected.
    CHECK_FALSE(fsm.CanTransition(AchievementsState::Active));
    REQUIRE(fsm.TransitionTo(AchievementsState::Ready).has_value());
    CHECK(fsm.CanTransition(AchievementsState::Active));

    for (const AchievementsState s : kAllStates) {
        CHECK(IsValidAchievementsTransition(s, s));
        CHECK_FALSE(AchievementsStateName(s).empty());
    }
}

TEST_CASE("achievements_memory_peek_view") {
    const std::array<byte, 8> raw = {
        byte{0x78}, byte{0x56}, byte{0x34}, byte{0x12}, byte{0xEF}, byte{0xCD}, byte{0xAB}, byte{0x90},
    };
    const MemoryPeekView span_view = MemoryPeekView::FromBytes(raw);
    CHECK(span_view.size() == 8U);
    CHECK_FALSE(span_view.empty());
    CHECK(span_view.PeekByte(0U) == Opt<u8>{0x78U});
    CHECK_FALSE(span_view.PeekByte(8U).has_value());
    CHECK(span_view.ReadLe<u16>(0U) == Opt<u16>{0x5678U});
    CHECK(span_view.ReadLe<u32>(0U) == Opt<u32>{0x12345678U});
    CHECK(span_view.ReadLe<u64>(0U) == Opt<u64>{0x90ABCDEF12345678ULL});
    CHECK_FALSE(span_view.ReadLe<u32>(6U).has_value());

    std::array<byte, 4> clipped{};
    CHECK(span_view.Peek(6U, clipped) == 2U);
    CHECK(clipped[0] == byte{0xAB});
    CHECK(clipped[1] == byte{0x90});

    // Callback-backed sparse reader.
    const MemoryPeekView sparse = MemoryPeekView::FromReader(0x1000ULL, [](u64 addr, MutByteSpan out) -> usize {
        for (usize i = 0; i < out.size(); ++i) {
            out[i] = static_cast<byte>((addr + i) & 0xFFU);
        }
        return out.size();
    });
    CHECK(sparse.PeekByte(0x0123ULL) == Opt<u8>{0x23U});
    CHECK(sparse.ReadLe<u16>(0x0123ULL) == Opt<u16>{0x2423U});
    CHECK_FALSE(sparse.ReadLe<u32>(0x0FFEULL).has_value());

    const MemoryPeekView empty_view;
    CHECK(empty_view.empty());
    CHECK_FALSE(empty_view.PeekByte(0U).has_value());
}

TEST_CASE("achievements_null_host_lifecycle_and_hardcore_gate") {
    NullAchievementsHost host;
    CHECK(host.GetState() == IAchievementsHost::State::Disabled);
    CHECK_FALSE(host.LoadGame({.content_hash = "abc", .title = "Test", .content_id = 1U}).has_value());

    REQUIRE(host.TransitionTo(IAchievementsHost::State::Offline).has_value());
    REQUIRE(host.TransitionTo(IAchievementsHost::State::Ready).has_value());
    REQUIRE(host.LoadGame({.content_hash = "deadbeef", .title = "Sample", .content_id = 42U}).has_value());
    CHECK(host.GetState() == IAchievementsHost::State::Active);
    CHECK(host.Identity().content_id == 42U);

    host.PollFrame(1.0 / 60.0);
    CHECK(host.FrameCount() == 1U);

    HardcoreBlockReason active_reason = HardcoreBlockReason::None;
    host.SetHardcoreRequested(true);
    host.SetHardcoreGate([&]() {
        if (active_reason == HardcoreBlockReason::None) {
            return HardcoreStatus{.allowed = true, .reason = HardcoreBlockReason::None, .detail = {}};
        }
        return HardcoreStatus{.allowed = false, .reason = active_reason, .detail = "blocked"};
    });
    CHECK(host.IsHardcoreEffective());

    std::vector<AchievementAward> observed;
    host.SetUnlockCallback([&](const AchievementAward& award) { observed.push_back(award); });

    CHECK(host.RecordUnlock({.id = 1U, .title = "First", .description = "d", .points = 10U, .hardcore = true}));
    CHECK_FALSE(host.RecordUnlock({.id = 1U, .title = "Dup", .description = "d", .points = 10U, .hardcore = true}));
    REQUIRE(host.UnlockedAwards().size() == 1U);
    CHECK(host.UnlockedAwards()[0].hardcore);
    REQUIRE(observed.size() == 1U);

    active_reason = HardcoreBlockReason::CheatsEnabled;
    CHECK_FALSE(host.IsHardcoreEffective());
    CHECK(host.RecordUnlock({.id = 2U, .title = "Second", .description = "d", .points = 5U, .hardcore = true}));
    REQUIRE(host.UnlockedAwards().size() == 2U);
    CHECK_FALSE(host.UnlockedAwards()[1].hardcore);

    active_reason = HardcoreBlockReason::SavestateLoaded;
    CHECK(host.EvaluateHardcoreGate().reason == HardcoreBlockReason::SavestateLoaded);

    host.UnloadGame();
    CHECK(host.GetState() == IAchievementsHost::State::Ready);
    CHECK(host.UnlockedAwards().empty());
    CHECK_FALSE(
        host.RecordUnlock({.id = 3U, .title = "Inactive", .description = "d", .points = 1U, .hardcore = false}));
}
