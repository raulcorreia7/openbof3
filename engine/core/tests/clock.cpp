#include <engine/core/clock.hpp>

#include <array>
#include <iostream>
#include <stdexcept>

namespace {

using namespace std::chrono_literals;

void check(bool condition, const char* message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

void test_partitioned_elapsed() {
    engine::core::FixedStepClock clock(9ms);
    std::uint64_t steps = 0;
    for (const auto elapsed : std::array{1ms, 17ms, 0ms, 2ms, 13ms}) {
        steps += clock.advance(elapsed);
    }
    engine::core::FixedStepClock combined(9ms);
    check(steps == 3 && steps == combined.advance(33ms), "partitioned steps differed");
    check(clock.remainder() == 6ms && clock.remainder() == combined.remainder(), "partitioned remainders differed");
    check(clock.step_duration() == 9ms, "step duration was lost");
    check(clock.step_seconds() > 0.0089 && clock.step_seconds() < 0.0091, "step_seconds differed");
}

void test_large_elapsed() {
    constexpr auto maximum = std::chrono::nanoseconds::max();
    engine::core::FixedStepClock clock(maximum);
    check(clock.advance(maximum - 1ns) == 0, "large substep produced a full step");
    check(clock.advance(maximum - 1ns) == 1, "large remainder overflowed");
    check(clock.remainder() == maximum - 2ns, "large remainder differed");
    check(clock.advance(2ns) == 1 && clock.remainder() == 0ns, "exact step boundary differed");
}

template <class Function> void check_rejected(Function function) {
    try {
        function();
    } catch (const std::invalid_argument&) {
        return;
    }
    throw std::runtime_error("invalid duration was accepted");
}

void test_invalid_elapsed() {
    check_rejected([] { engine::core::FixedStepClock clock(0ns); });
    check_rejected([] { engine::core::FixedStepClock clock(-1ns); });
    engine::core::FixedStepClock clock(3ns);
    check(clock.advance(2ns) == 0, "substep produced a full step");
    check_rejected([&clock] { clock.advance(-1ns); });
    check(clock.remainder() == 2ns, "invalid elapsed time changed the remainder");
}

} // namespace

int main() {
    try {
        test_partitioned_elapsed();
        test_large_elapsed();
        test_invalid_elapsed();
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
