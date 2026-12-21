#include <bof3/field_controls.hpp>
#include <bof3/types.hpp>

#include "session_encounter.h"
#include "session_field.h"

#include <span>

using bof3::usize;

bof3::u32 session_encounter_find(const bof3::u8* rows, bof3::u32 count, bof3::u32 stride, bof3::u32 x, bof3::u32 y) {
    if (!rows || stride < 4) return count;
    const auto contains = session_field_controls().encounters.contains;
    const std::span data{rows, usize{count} * stride};
    for (bof3::u32 i = 0; i < count; ++i) {
        const auto row = data.subspan(usize{i} * stride, stride);
        if (contains({row[0], row[1], row[2], row[3]}, x, y)) return i;
    }
    return count;
}

bof3::u32 session_encounter_arm(bof3::u32 base, bof3::u32 cap, bof3::u32 previous, bof3::i32 keep) {
    constexpr bof3::EncounterPacing::Providers providers{
        encounter_random, encounter_party_size,
        [](bof3::u32 slot, bool mantle) { return encounter_equipped(slot, mantle) != 0; }};
    const auto arm = session_field_controls().encounters.arm;
    const auto roll = arm(base, cap, previous, keep != 0, providers);
    // Bell Collar halves the stored byte, including any Holy Mantle overflow.
    const auto stored = static_cast<bof3::u8>(roll.steps);
    return roll.halve ? stored / 2u : stored;
}

bof3::u32 session_encounter_distance(bof3::u32 steps, bof3::i32 running) {
    const auto& policy = session_field_controls().encounters;
    return policy.scaled_distance(policy.distance(steps, running != 0));
}

bof3::u32 session_encounter_route(bof3::u32 distance, bof3::u32 threshold, bof3::i32 draw_time, bof3::i32 blocked,
                                  bof3::i32 on_map, bof3::i32 hidden) {
    using Route = bof3::EncounterPacing::Route;
    static_assert(static_cast<bof3::u32>(Route::Wait) == ENCOUNTER_WAIT &&
                  static_cast<bof3::u32>(Route::World) == ENCOUNTER_WORLD &&
                  static_cast<bof3::u32>(Route::Field) == ENCOUNTER_FIELD);
    const auto& policy = session_field_controls().encounters;
    return static_cast<bof3::u32>(policy.decide_route(
        {distance, threshold, draw_time, blocked != 0, on_map != 0, hidden != 0}, policy.last_draw_time));
}
