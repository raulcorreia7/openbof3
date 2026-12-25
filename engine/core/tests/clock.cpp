#include <engine/core/clock.hpp>

#include <array>
#include <doctest/doctest.h>
#include <stdexcept>

namespace {

using namespace std::chrono_literals;

TEST_CASE("clock: test_partitioned_elapsed") {
    core::FixedStepClock clock(9ms);
    core::u64 steps = 0;
    for (const auto elapsed : std::array{1ms, 17ms, 0ms, 2ms, 13ms}) {
        steps += clock.Advance(elapsed);
    }
    core::FixedStepClock combined(9ms);
    REQUIRE_MESSAGE((steps == 3 && steps == combined.Advance(33ms)), "partitioned steps differed");
    REQUIRE_MESSAGE((clock.Remainder() == 6ms && clock.Remainder() == combined.Remainder()),
                    "partitioned remainders differed");
    REQUIRE_MESSAGE(clock.StepDuration() == 9ms, "step duration was lost");
    REQUIRE_MESSAGE((clock.StepSeconds() > 0.0089 && clock.StepSeconds() < 0.0091), "step_seconds differed");
}

TEST_CASE("clock: test_large_elapsed") {
    constexpr auto kMaximum = std::chrono::nanoseconds::max();
    core::FixedStepClock clock(kMaximum);
    REQUIRE_MESSAGE(clock.Advance(kMaximum - 1ns) == 0, "large substep produced a full step");
    REQUIRE_MESSAGE(clock.Advance(kMaximum - 1ns) == 1, "large remainder overflowed");
    REQUIRE_MESSAGE(clock.Remainder() == kMaximum - 2ns, "large remainder differed");
    REQUIRE_MESSAGE((clock.Advance(2ns) == 1 && clock.Remainder() == 0ns), "exact step boundary differed");
}

template <class Function> void CheckRejected(Function function) {
    try {
        function();
    } catch (const std::invalid_argument&) {
        return;
    }
    throw std::runtime_error("invalid duration was accepted");
}

TEST_CASE("clock: test_invalid_elapsed") {
    CheckRejected([] { core::FixedStepClock clock(0ns); });
    CheckRejected([] { core::FixedStepClock clock(-1ns); });
    core::FixedStepClock clock(3ns);
    REQUIRE_MESSAGE(clock.Advance(2ns) == 0, "substep produced a full step");
    CheckRejected([&clock] { clock.Advance(-1ns); });
    REQUIRE_MESSAGE(clock.Remainder() == 2ns, "invalid elapsed time changed the remainder");
}

} // namespace
