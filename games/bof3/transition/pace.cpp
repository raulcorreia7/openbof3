#include <bof3/types.hpp>

#include "session_pace.h"

using bof3::u16;

// The live compatibility API observes halfwords, including the desert's
// doubled threshold and the wrapping subtraction used by weighted spawns.
bof3::u32 session_steps() {
    return static_cast<u16>(session_pace().steps);
}

void session_steps_set(bof3::u32 value) {
    session_pace().steps = static_cast<u16>(value);
}

bof3::u32 session_phase() {
    return static_cast<u16>(session_pace().phase);
}

void session_phase_set(bof3::u32 value) {
    session_pace().phase = static_cast<u16>(value);
}

bof3::u32 session_threshold() {
    return static_cast<u16>(session_pace().threshold);
}

void session_threshold_set(bof3::u32 value) {
    session_pace().arm(static_cast<u16>(value));
}

bof3::u32 session_pace_release() {
    return static_cast<u16>(session_pace().release());
}

void session_pace_resume(bof3::u32 flags) {
    auto& progress = session_pace();
    if (progress.released) progress.arm(static_cast<u16>(flags));
}

PaceBeat session_pace_actor(bof3::u32 kind, bof3::i32 sample, bof3::i32 start, bof3::i32 pending) {
    using Pace = bof3::EncounterPacing;
    if (kind > static_cast<bof3::u32>(Pace::Cadence::Alternate)) return {};
    const auto beat = session_pace().actor(static_cast<Pace::Cadence>(kind), sample != 0, start != 0, pending != 0);
    return {beat.moves, beat.ready, beat.start};
}
