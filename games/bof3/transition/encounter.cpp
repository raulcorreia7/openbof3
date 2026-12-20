#include <bof3/field_controls.hpp>

#include "session_encounter.h"
#include "session_field.h"

#include <cstddef>
#include <span>

unsigned session_encounter_find(const unsigned char* rows, unsigned count, unsigned stride, unsigned x, unsigned y) {
    if (!rows || stride < 4) return count;
    const auto contains = session_field_controls().encounters.contains;
    const std::span data{rows, std::size_t{count} * stride};
    for (unsigned i = 0; i < count; ++i) {
        const auto row = data.subspan(std::size_t{i} * stride, stride);
        if (contains({row[0], row[1], row[2], row[3]}, x, y)) return i;
    }
    return count;
}

unsigned session_encounter_arm(unsigned base, unsigned cap, unsigned previous, int keep) {
    constexpr bof3::EncounterPacing::Providers providers{
        encounter_random, encounter_party_size,
        [](unsigned slot, bool mantle) { return encounter_equipped(slot, mantle) != 0; }};
    const auto arm = session_field_controls().encounters.arm;
    const auto roll = arm(base, cap, previous, keep != 0, providers);
    // Bell Collar halves the stored byte, including any Holy Mantle overflow.
    const auto stored = static_cast<unsigned char>(roll.steps);
    return roll.halve ? stored / 2u : stored;
}

unsigned session_encounter_distance(unsigned steps, int running) {
    const auto& policy = session_field_controls().encounters;
    return policy.scaled_distance(policy.distance(steps, running != 0));
}

unsigned session_encounter_route(unsigned distance, unsigned threshold, int draw_time, int blocked, int on_map,
                                 int hidden) {
    using Route = bof3::EncounterPacing::Route;
    static_assert(static_cast<unsigned>(Route::Wait) == ENCOUNTER_WAIT &&
                  static_cast<unsigned>(Route::World) == ENCOUNTER_WORLD &&
                  static_cast<unsigned>(Route::Field) == ENCOUNTER_FIELD);
    const auto& policy = session_field_controls().encounters;
    return static_cast<unsigned>(policy.decide_route(
        {distance, threshold, draw_time, blocked != 0, on_map != 0, hidden != 0}, policy.last_draw_time));
}
