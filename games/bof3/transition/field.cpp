#include <bof3/field_controls.hpp>

#include "session_field.h"

#include <cstdlib>
#include <limits>

unsigned session_field_directions(unsigned keys, int confused) {
    return session_field_controls().directions(keys, confused != 0);
}

int session_field_facing(unsigned keys) {
    const auto direction = session_field_controls().face(keys);
    return direction == bof3::FieldControls::Facing::None ? -1 : static_cast<int>(direction);
}

unsigned session_turn_ticks(void) {
    return session_field_controls().turn_ticks;
}

int session_field_pace(int poisoned, int locked, int walk_only, int held, unsigned auto_run) {
    using Pace = bof3::FieldControls::Pace;
    const auto pace = session_field_controls().pace({poisoned != 0, locked != 0, walk_only != 0, held != 0, auto_run});
    return pace == Pace::Keep ? -1 : static_cast<int>(pace == Pace::Run);
}

FieldStride session_field_stride(unsigned ticks, int running) {
    const auto step = session_field_controls().stride(ticks, running != 0);
    return {step.remaining, step.end, step.animate};
}

int session_field_path(int x0, int y0, int x1, int y1, unsigned (*clearance)(int, int), int single) {
    const auto& field = session_field_controls();
    if (single) return field.path.step({x0, y0}, {x1, y1}, clearance);
    // Only the original overlay uses a signed byte for the remaining distance.
    // A longer route can never complete in that budget, even with both axes advancing.
    if (std::abs(x0 - x1) + std::abs(y0 - y1) > std::numeric_limits<std::int8_t>::max()) return 0;
    return field.path.walk({x0, y0}, {x1, y1}, clearance);
}
