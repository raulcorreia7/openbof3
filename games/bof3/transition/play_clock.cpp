#include <bof3/play_clock.hpp>
#include <bof3/types.hpp>

#include "session_play_clock.h"

namespace {

bof3::PlayClock::Time time_from(const SessionPlayClockTime& source) noexcept {
    return {source.hours, source.minutes, source.seconds, source.thirtieths};
}

SessionPlayClockTime time_to(const bof3::PlayClock::Time& source) noexcept {
    return {static_cast<bof3::u8>(source.hours), source.minutes, source.seconds, source.thirtieths};
}

bof3::PlayClock::State state_from(const SessionPlayClockState& source) noexcept {
    return {time_from(source.play_clock), time_from(source.celerity_timer), time_from(source.bonebreak_timer)};
}

SessionPlayClockState state_to(const bof3::PlayClock::State& source) noexcept {
    return {time_to(source.play_clock), time_to(source.celerity_timer), time_to(source.bonebreak_timer)};
}

} // namespace

struct SessionPlayClockState session_play_clock_update(struct SessionPlayClockState state, bof3::i32 camera,
                                                       bof3::u32 hour_limit) {
    using Phase = bof3::PlayClock::Phase;
    const auto& policy = session_play_clock();
    return state_to(policy.update(state_from(state), camera ? Phase::SceneCamera : Phase::Playing, hour_limit));
}
