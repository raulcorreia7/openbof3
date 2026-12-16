#include "session_pace.h"

#include <cstdint>

// The live compatibility API observes halfwords, including the desert's
// doubled threshold and the wrapping subtraction used by weighted spawns.
unsigned session_steps() {
    return static_cast<std::uint16_t>(session_pace().steps);
}

void session_steps_set(unsigned value) {
    session_pace().steps = static_cast<std::uint16_t>(value);
}

unsigned session_phase() {
    return static_cast<std::uint16_t>(session_pace().phase);
}

void session_phase_set(unsigned value) {
    session_pace().phase = static_cast<std::uint16_t>(value);
}

unsigned session_threshold() {
    return static_cast<std::uint16_t>(session_pace().threshold);
}

void session_threshold_set(unsigned value) {
    session_pace().arm(static_cast<std::uint16_t>(value));
}

unsigned session_pace_release() {
    return static_cast<std::uint16_t>(session_pace().release());
}

void session_pace_resume(unsigned flags) {
    auto& progress = session_pace();
    if (progress.released) progress.arm(static_cast<std::uint16_t>(flags));
}

PaceBeat session_pace_actor(unsigned kind, int sample, int start, int pending) {
    using Pace = bof3::EncounterPacing;
    if (kind > static_cast<unsigned>(Pace::Cadence::Alternate)) return {};
    const auto beat = session_pace().actor(static_cast<Pace::Cadence>(kind), sample != 0, start != 0, pending != 0);
    return {beat.moves, beat.ready, beat.start};
}
