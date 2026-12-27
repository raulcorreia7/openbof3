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

TEST_CASE("clock: FrameClock clamps spiral-of-death deltas and stays monotonic") {
    const auto t0 = core::FrameClock::Clock::now();
    core::FrameClock frame_clock(t0);
    CHECK(frame_clock.MaxFrameDt() == doctest::Approx(0.25));

    // Normal 60Hz frame
    const core::f64 dt1 = frame_clock.Tick(t0 + 16ms);
    CHECK(dt1 == doctest::Approx(0.016));
    CHECK(frame_clock.FrameCount() == 1u);

    // Spiral-of-death spike (2 seconds) clamped to 0.25s
    const core::f64 dt2 = frame_clock.Tick(t0 + 2016ms);
    CHECK(dt2 == doctest::Approx(0.25));
    CHECK(frame_clock.LastDt() == doctest::Approx(0.25));
    CHECK(frame_clock.TotalSeconds() == doctest::Approx(0.266));

    // Non-monotonic / backward timestamp produces 0.0
    const core::f64 dt3 = frame_clock.Tick(t0 + 1000ms);
    CHECK(dt3 == doctest::Approx(0.0));

    // Reset clears last_dt and advances baseline
    frame_clock.Reset(t0 + 5000ms);
    CHECK(frame_clock.LastDt() == doctest::Approx(0.0));
    CHECK(frame_clock.Tick(t0 + 5010ms) == doctest::Approx(0.010));
}

TEST_CASE("clock: SleepPreciseNs and SleepPreciseUntil honor non-positive and short deadlines") {
    using Clock = std::chrono::steady_clock;
    // Non-positive durations and past deadlines must return promptly without blocking.
    const auto t_nop_start = Clock::now();
    core::SleepPreciseNs(0);
    core::SleepPreciseNs(-1000);
    core::SleepPreciseUntil(t_nop_start - 1ms);
    CHECK((Clock::now() - t_nop_start) < 50ms);

    // Short positive sleep reaches the requested target duration.
    const auto t_sleep_start = Clock::now();
    core::SleepPreciseNs(1'500'000);
    const auto elapsed_ns = std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now() - t_sleep_start).count();
    CHECK(elapsed_ns >= 1'000'000);
    CHECK(elapsed_ns < 250'000'000);

    const auto target = Clock::now() + 2ms;
    core::SleepPreciseUntil(target);
    CHECK(Clock::now() >= target);
}

} // namespace
