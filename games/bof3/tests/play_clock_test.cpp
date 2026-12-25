#include <bof3/assets/schema/types.hpp>
#include <bof3/systems/core/play_clock_rules.hpp>

#include <array>
#include <doctest/doctest.h>

namespace {

using PlayClock = bof3::PlayClock;
using Time = PlayClock::Time;
using Phase = PlayClock::Phase;
using State = PlayClock::State;

TEST_CASE("Modern play time crosses save clock limits without rolling over") {
    const PlayClock policy;
    REQUIRE(policy.Valid());
    const State before{{99, 59, 59, 29}, {}, {}};
    CHECK(policy.Update(before, Phase::Playing).play_clock == Time{100, 0, 0, 0});
    CHECK(policy.Update(before, Phase::Playing, 99) == before);
    CHECK(policy.advance(Time{1ULL << 36, 59, 59, 29}, PlayClock::kUnlimited) == Time{(1ULL << 36) + 1, 0, 0, 0});
    CHECK(policy.advance(Time{PlayClock::kUnlimited, 59, 59, 29}, PlayClock::kUnlimited) ==
          Time{PlayClock::kUnlimited, 59, 59, 29});
}

TEST_CASE("PlayClock advance carries through thirtieths, seconds, minutes and hours") {
    const PlayClock policy;
    struct Boundary {
        Time before;
        Time after;
    };
    const std::array<Boundary, 12> cases{{
        {{0, 0, 0, 0}, {0, 0, 0, 1}},
        {{0, 0, 0, 28}, {0, 0, 0, 29}},
        {{0, 0, 0, 29}, {0, 0, 1, 0}},
        {{0, 0, 59, 29}, {0, 1, 0, 0}},
        {{0, 59, 59, 29}, {1, 0, 0, 0}},
        {{12, 34, 59, 29}, {12, 35, 0, 0}},
        {{98, 59, 59, 29}, {99, 0, 0, 0}},
        {{99, 0, 0, 0}, {99, 0, 0, 1}},
        {{99, 59, 58, 29}, {99, 59, 59, 0}},
        {{99, 59, 59, 0}, {99, 59, 59, 0}},
        {{99, 59, 59, 15}, {99, 59, 59, 15}},
        {{99, 59, 59, 29}, {99, 59, 59, 29}},
    }};
    for (const auto& item : cases) CHECK(policy.advance(item.before, 99) == item.after);
}

TEST_CASE("PlayClock countdown borrows across empty fields and stops at zero") {
    const PlayClock policy;
    struct Boundary {
        Time before;
        Time after;
    };
    const std::array<Boundary, 10> cases{{
        {{0, 0, 0, 0}, {0, 0, 0, 0}},
        {{0, 0, 0, 1}, {0, 0, 0, 0}},
        {{0, 0, 0, 29}, {0, 0, 0, 28}},
        {{0, 0, 1, 0}, {0, 0, 0, 29}},
        {{0, 1, 0, 0}, {0, 0, 59, 29}},
        {{0, 2, 3, 0}, {0, 2, 2, 29}},
        {{1, 0, 0, 0}, {0, 59, 59, 29}},
        {{5, 12, 34, 7}, {5, 12, 34, 6}},
        {{5, 12, 34, 0}, {5, 12, 33, 29}},
        {{99, 59, 59, 0}, {99, 59, 58, 29}},
    }};
    for (const auto& item : cases) CHECK(policy.countdown(item.before) == item.after);
}

TEST_CASE("PlayClock preserves the scene camera request gate and value boundaries") {
    const PlayClock policy;
    const std::array<State, 4> states{{
        {{0, 0, 0, 0}, {0, 0, 0, 0}, {0, 0, 0, 0}},
        {{0, 0, 0, 29}, {0, 0, 1, 0}, {1, 0, 0, 0}},
        {{98, 59, 59, 29}, {99, 59, 59, 0}, {1, 2, 3, 4}},
        {{99, 59, 59, 29}, {0, 0, 0, 0}, {12, 34, 56, 7}},
    }};
    for (const auto& state : states) {
        CHECK(policy.Update(state, Phase::SceneCamera, 99) == state);
        CHECK(policy.Update(state, Phase::Playing, 99) == State{policy.advance(state.play_clock, 99),
                                                                policy.countdown(state.celerity_timer),
                                                                policy.countdown(state.bonebreak_timer)});
    }
}

TEST_CASE("PlayClock callbacks replace timing per world without shared state") {
    const PlayClock first;
    PlayClock second;
    const State input{{1, 2, 3, 4}, {0, 0, 1, 0}, {2, 0, 0, 0}};
    CHECK(second.Valid());
    CHECK(second.Update(input, Phase::SceneCamera) == input);

    second.suspended = [](Phase phase) noexcept { return phase == Phase::Playing; };
    second.advance = [](Time time, bof3::u64) noexcept {
        time.hours += 10u;
        return time;
    };
    second.countdown = [](Time time) noexcept {
        time.minutes += 1u;
        return time;
    };
    CHECK(second.Valid());

    CHECK(second.Update(input, Phase::Playing) == input);
    CHECK(second.Update(input, Phase::SceneCamera) == State{{11, 2, 3, 4}, {0, 1, 1, 0}, {2, 1, 0, 0}});
    CHECK(first.Update(input, Phase::Playing) == State{{1, 2, 3, 5}, {0, 0, 0, 29}, {1, 59, 59, 29}});

    second.suspended = nullptr;
    CHECK_FALSE(second.Valid());
    CHECK(first.Valid());
}

} // namespace
