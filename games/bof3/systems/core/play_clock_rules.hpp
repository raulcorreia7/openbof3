#pragma once

#include <bof3/assets/schema/types.hpp>

#include <cstdint>
#include <limits>

namespace bof3 {

// Play time and both status timers share the same 30 Hz clock. Only the
// caller that writes a bounded save format needs to supply an hour limit.
struct PlayClock {
    static constexpr u8 kThirtiethsPerSecond = 30;
    static constexpr u8 kSecondsPerMinute = 60;
    static constexpr u8 kMinutesPerHour = 60;

    struct Time {
        u64 hours{};
        u8 minutes{}, seconds{}, thirtieths{};

        [[nodiscard]] constexpr bool Stopped(u64 limit) const noexcept {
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

    enum class Phase : u8 { Playing, SceneCamera };

    static constexpr auto kUnlimited = std::numeric_limits<u64>::max();

    [[nodiscard]] static constexpr Time AdvanceDefault(Time time, u64 limit) noexcept {
        if (time.Stopped(limit) || ++time.thirtieths < kThirtiethsPerSecond) return time;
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

    [[nodiscard]] static constexpr Time CountdownDefault(Time time) noexcept {
        if (time == Time{}) return time;
        // The borrow flag is the sign bit of the result, including after loading
        // a clock with noncanonical subfields.
        if (static_cast<i8>(--time.thirtieths) >= 0) return time;
        time.thirtieths = kThirtiethsPerSecond - 1;
        if (static_cast<i8>(--time.seconds) >= 0) return time;
        time.seconds = kSecondsPerMinute - 1;
        if (static_cast<i8>(--time.minutes) >= 0) return time;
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
    Time (*advance)(Time, u64) noexcept = AdvanceDefault;
    Time (*countdown)(Time) noexcept = CountdownDefault;

    [[nodiscard]] State Update(State state, Phase phase, u64 limit = kUnlimited) const noexcept {
        if (suspended(phase)) return state;
        state.play_clock = advance(state.play_clock, limit);
        state.celerity_timer = countdown(state.celerity_timer);
        state.bonebreak_timer = countdown(state.bonebreak_timer);
        return state;
    }

    [[nodiscard]] bool Valid() const noexcept { return suspended && advance && countdown; }
};

} // namespace bof3
