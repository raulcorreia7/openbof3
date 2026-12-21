#include <engine/core/clock.hpp>

#include <array>
#include <doctest/doctest.h>
#include <stdexcept>

namespace {

using namespace std::chrono_literals;

TEST_CASE("clock: test_partitioned_elapsed") {
    engine::core::FixedStepClock clock(9ms);
    engine::types::u64 steps = 0;
    for (const auto elapsed : std::array{1ms, 17ms, 0ms, 2ms, 13ms}) {
        steps += clock.advance(elapsed);
    }
    engine::core::FixedStepClock combined(9ms);
    REQUIRE_MESSAGE((steps == 3 && steps == combined.advance(33ms)), "partitioned steps differed");
    REQUIRE_MESSAGE((clock.remainder() == 6ms && clock.remainder() == combined.remainder()),
                    "partitioned remainders differed");
    REQUIRE_MESSAGE(clock.step_duration() == 9ms, "step duration was lost");
    REQUIRE_MESSAGE((clock.step_seconds() > 0.0089 && clock.step_seconds() < 0.0091), "step_seconds differed");
}

TEST_CASE("clock: test_large_elapsed") {
    constexpr auto maximum = std::chrono::nanoseconds::max();
    engine::core::FixedStepClock clock(maximum);
    REQUIRE_MESSAGE(clock.advance(maximum - 1ns) == 0, "large substep produced a full step");
    REQUIRE_MESSAGE(clock.advance(maximum - 1ns) == 1, "large remainder overflowed");
    REQUIRE_MESSAGE(clock.remainder() == maximum - 2ns, "large remainder differed");
    REQUIRE_MESSAGE((clock.advance(2ns) == 1 && clock.remainder() == 0ns), "exact step boundary differed");
}

template <class Function> void check_rejected(Function function) {
    try {
        function();
    } catch (const std::invalid_argument&) {
        return;
    }
    throw std::runtime_error("invalid duration was accepted");
}

TEST_CASE("clock: test_invalid_elapsed") {
    check_rejected([] { engine::core::FixedStepClock clock(0ns); });
    check_rejected([] { engine::core::FixedStepClock clock(-1ns); });
    engine::core::FixedStepClock clock(3ns);
    REQUIRE_MESSAGE(clock.advance(2ns) == 0, "substep produced a full step");
    check_rejected([&clock] { clock.advance(-1ns); });
    REQUIRE_MESSAGE(clock.remainder() == 2ns, "invalid elapsed time changed the remainder");
}

} // namespace
