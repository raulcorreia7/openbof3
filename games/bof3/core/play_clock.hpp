#pragma once

// Retail 30 Hz play clock and status countdown timers (Celerity, Bonebreak).
// Suspended during scene camera phases; supports unbounded play time or bounded retail save caps.

#include <engine/core/scalars.hpp>

#include <limits>

namespace bof3::core {

using ::core::i8;
using ::core::u64;
using ::core::u8;

struct PlayClock {
    static constexpr u8 kThirtiethsPerSecond = 30u;
    static constexpr u8 kSecondsPerMinute = 60u;
    static constexpr u8 kMinutesPerHour = 60u;
    static constexpr u64 kUnlimitedHours = std::numeric_limits<u64>::max();
    static constexpr u64 kRetailSaveHourCap = 99u;

    struct Time {
        u64 hours = 0u;
        u8 minutes = 0u;
        u8 seconds = 0u;
        u8 thirtieths = 0u;

        [[nodiscard]] constexpr bool Stopped(u64 hour_limit) const noexcept {
            return hours == hour_limit && minutes == kMinutesPerHour - 1u && seconds == kSecondsPerMinute - 1u;
        }

        [[nodiscard]] constexpr u64 TotalTicks() const noexcept {
            const u64 total_seconds = (hours * 3600u) + (static_cast<u64>(minutes) * 60u) + seconds;
            return (total_seconds * kThirtiethsPerSecond) + thirtieths;
        }

        [[nodiscard]] constexpr bool operator==(const Time&) const noexcept = default;
    };

    struct State {
        Time play_clock{};
        Time celerity_timer{};
        Time bonebreak_timer{};

        [[nodiscard]] constexpr bool operator==(const State&) const noexcept = default;
    };

    enum class Phase : u8 {
        Playing = 0,
        SceneCamera = 1,
    };

    [[nodiscard]] static constexpr Time Advance(Time time, u64 hour_limit = kUnlimitedHours) noexcept {
        if (time.Stopped(hour_limit) || ++time.thirtieths < kThirtiethsPerSecond) return time;
        time.thirtieths = 0u;
        if (++time.seconds < kSecondsPerMinute) return time;
        time.seconds = 0u;
        if (++time.minutes < kMinutesPerHour) return time;
        if (time.hours < hour_limit) {
            time.minutes = 0u;
            ++time.hours;
        } else {
            time.minutes = kMinutesPerHour - 1u;
            time.seconds = kSecondsPerMinute - 1u;
        }
        return time;
    }

    [[nodiscard]] static constexpr Time Countdown(Time time) noexcept {
        if (time == Time{}) return time;
        if (static_cast<i8>(--time.thirtieths) >= 0) return time;
        time.thirtieths = kThirtiethsPerSecond - 1u;
        if (static_cast<i8>(--time.seconds) >= 0) return time;
        time.seconds = kSecondsPerMinute - 1u;
        if (static_cast<i8>(--time.minutes) >= 0) return time;
        if (time.hours > 0u) {
            time.minutes = kMinutesPerHour - 1u;
            --time.hours;
        } else {
            time.minutes = 0u;
            time.seconds = 0u;
        }
        return time;
    }

    [[nodiscard]] static constexpr State Step(State state, Phase phase, u64 hour_limit = kUnlimitedHours) noexcept {
        if (phase == Phase::SceneCamera) return state;
        state.play_clock = Advance(state.play_clock, hour_limit);
        state.celerity_timer = Countdown(state.celerity_timer);
        state.bonebreak_timer = Countdown(state.bonebreak_timer);
        return state;
    }
};

} // namespace bof3::core
