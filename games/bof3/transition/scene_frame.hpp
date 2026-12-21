#pragma once

#include <bof3/scenario_state.hpp>
#include <bof3/types.hpp>

#include "session_scene_frame.h"

#include <algorithm>
#include <cstddef>
#include <iterator>
#include <utility>

namespace bof3::transition {

static_assert(sizeof(::ScenarioState) == 16);
static_assert(offsetof(SessionSceneFrame, variables) == 16);
static_assert(alignof(SessionSceneFrame) >= alignof(u32));
inline constexpr auto script_slots = std::size(SessionSceneFrame{}.variables.bytes);

[[nodiscard]] constexpr i32 signed_operand(u8 raw) noexcept {
    return raw < 0x80 ? raw : raw - 0x100;
}

// Suspended scripts keep pointers into this window across ticks.
[[nodiscard]] inline bool begin_scene_frame(SessionSceneFrame& frame, const ScenarioState& scene) noexcept {
    if (scene.variables.size() < script_slots || !std::in_range<i8>(scene.scenario_id) ||
        !std::in_range<u8>(scene.flags) || !std::in_range<u8>(scene.mode) ||
        !std::in_range<u8>(scene.staged_actor_slot) || !std::in_range<i8>(scene.step) ||
        !std::in_range<u8>(scene.sub_step) || !std::in_range<u16>(scene.timer) ||
        !std::in_range<u16>(scene.last_encounter_steps))
        return false;
    for (usize i = 0; i < script_slots; ++i) {
        if (!std::in_range<u8>(scene.variables[i])) return false;
    }
    auto& cursor = frame.cursor;
    cursor.scenario_id = static_cast<i8>(scene.scenario_id);
    cursor.flags_01 = static_cast<u8>(scene.flags);
    cursor.mode = static_cast<u8>(scene.mode);
    cursor.staged_actor_slot = static_cast<u8>(scene.staged_actor_slot);
    cursor.step = static_cast<i8>(scene.step);
    cursor.sub_step = static_cast<u8>(scene.sub_step);
    cursor.timer = static_cast<u16>(scene.timer);
    cursor.last_encounter_steps = static_cast<u16>(scene.last_encounter_steps);
    std::copy_n(scene.variables.begin(), script_slots, frame.variables.bytes);
    return true;
}

[[nodiscard]] inline bool end_scene_frame(ScenarioState& scene, const SessionSceneFrame& frame) noexcept {
    if (scene.variables.size() < script_slots) return false;
    const auto& cursor = frame.cursor;
    scene.scenario_id = signed_operand(static_cast<u8>(cursor.scenario_id));
    scene.flags = cursor.flags_01;
    scene.mode = cursor.mode;
    scene.staged_actor_slot = cursor.staged_actor_slot;
    scene.step = signed_operand(static_cast<u8>(cursor.step));
    scene.sub_step = cursor.sub_step;
    scene.timer = cursor.timer;
    scene.last_encounter_steps = cursor.last_encounter_steps;
    std::copy_n(frame.variables.bytes, script_slots, scene.variables.begin());
    return true;
}

} // namespace bof3::transition
