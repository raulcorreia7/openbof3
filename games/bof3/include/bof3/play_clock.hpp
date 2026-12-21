#pragma once

#include <cstdint>
#include <limits>

namespace bof3 {

// Play time and both status timers share the same 30 Hz clock. Only the
// caller that writes a bounded save format needs to supply an hour limit.
struct PlayClock {
    static constexpr std::uint8_t kThirtiethsPerSecond = 30;
    static constexpr std::uint8_t kSecondsPerMinute = 60;
    static constexpr std::uint8_t kMinutesPerHour = 60;

    struct Time {
        std::uint64_t hours{};
        std::uint8_t minutes{}, seconds{}, thirtieths{};

        [[nodiscard]] constexpr bool stopped(std::uint64_t limit) const noexcept {
            return hours == limit && minutes == kMinutesPerHour - 1 && seconds == kSecondsPerMinute - 1;
        }
        [[nodiscard]] constexpr bool operator==(const Time&) const noexcept = default;
    };

    struct State {
        Time play_clock{};
        Time celerity_timer{};
        Time bonebreak_timer{};

        [[nodiscard]] constexpr bool operator==(const State&) const noexcept = default;
    };

    enum class Phase : std::uint8_t { Playing, SceneCamera };

    static constexpr auto kUnlimited = std::numeric_limits<std::uint64_t>::max();

    [[nodiscard]] static constexpr Time advance_default(Time time, std::uint64_t limit) noexcept {
        if (time.stopped(limit) || ++time.thirtieths < kThirtiethsPerSecond) return time;
        time.thirtieths = 0;
        if (++time.seconds < kSecondsPerMinute) return time;
        time.seconds = 0;
        if (++time.minutes < kMinutesPerHour) return time;
        if (time.hours < limit) {
            time.minutes = 0;
            ++time.hours;
        } else {
            time.minutes = kMinutesPerHour - 1;
            time.seconds = kSecondsPerMinute - 1;
        }
        return time;
    }

    [[nodiscard]] static constexpr Time countdown_default(Time time) noexcept {
        if (time == Time{}) return time;
        // The borrow flag is the sign bit of the result, including after loading
        // a clock with noncanonical subfields.
        if (static_cast<std::int8_t>(--time.thirtieths) >= 0) return time;
        time.thirtieths = kThirtiethsPerSecond - 1;
        if (static_cast<std::int8_t>(--time.seconds) >= 0) return time;
        time.seconds = kSecondsPerMinute - 1;
        if (static_cast<std::int8_t>(--time.minutes) >= 0) return time;
        if (time.hours) {
            time.minutes = kMinutesPerHour - 1;
            --time.hours;
        } else {
            time.minutes = 0;
            time.seconds = 0;
        }
        return time;
    }

    bool (*suspended)(Phase) noexcept = [](Phase phase) noexcept { return phase == Phase::SceneCamera; };
    Time (*advance)(Time, std::uint64_t) noexcept = advance_default;
    Time (*countdown)(Time) noexcept = countdown_default;

    [[nodiscard]] State update(State state, Phase phase, std::uint64_t limit = kUnlimited) const noexcept {
        if (suspended(phase)) return state;
        state.play_clock = advance(state.play_clock, limit);
        state.celerity_timer = countdown(state.celerity_timer);
        state.bonebreak_timer = countdown(state.bonebreak_timer);
        return state;
    }

    [[nodiscard]] bool valid() const noexcept { return suspended && advance && countdown; }
};

} // namespace bof3
