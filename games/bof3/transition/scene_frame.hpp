#pragma once

#include <bof3/scenario_state.hpp>

#include "session_scene_frame.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <utility>

namespace bof3::transition {

static_assert(sizeof(::ScenarioState) == 16);
static_assert(offsetof(SessionSceneFrame, variables) == 16);
static_assert(alignof(SessionSceneFrame) >= alignof(unsigned));
inline constexpr auto script_slots = std::size(SessionSceneFrame{}.variables.bytes);

[[nodiscard]] constexpr std::int32_t signed_operand(std::uint8_t raw) noexcept {
    return raw < 0x80 ? raw : raw - 0x100;
}

// Suspended scripts keep pointers into this window across ticks.
[[nodiscard]] inline bool begin_scene_frame(SessionSceneFrame& frame, const ScenarioState& scene) noexcept {
    if (scene.variables.size() < script_slots || !std::in_range<signed char>(scene.scenario_id) ||
        !std::in_range<unsigned char>(scene.flags) || !std::in_range<unsigned char>(scene.mode) ||
        !std::in_range<unsigned char>(scene.staged_actor_slot) || !std::in_range<signed char>(scene.step) ||
        !std::in_range<unsigned char>(scene.sub_step) || !std::in_range<unsigned short>(scene.timer) ||
        !std::in_range<unsigned short>(scene.last_encounter_steps))
        return false;
    for (std::size_t i = 0; i < script_slots; ++i) {
        if (!std::in_range<unsigned char>(scene.variables[i])) return false;
    }
    auto& cursor = frame.cursor;
    cursor.scenario_id = static_cast<signed char>(scene.scenario_id);
    cursor.flags_01 = static_cast<unsigned char>(scene.flags);
    cursor.mode = static_cast<unsigned char>(scene.mode);
    cursor.staged_actor_slot = static_cast<unsigned char>(scene.staged_actor_slot);
    cursor.step = static_cast<signed char>(scene.step);
    cursor.sub_step = static_cast<unsigned char>(scene.sub_step);
    cursor.timer = static_cast<unsigned short>(scene.timer);
    cursor.last_encounter_steps = static_cast<unsigned short>(scene.last_encounter_steps);
    std::copy_n(scene.variables.begin(), script_slots, frame.variables.bytes);
    return true;
}

[[nodiscard]] inline bool end_scene_frame(ScenarioState& scene, const SessionSceneFrame& frame) noexcept {
    if (scene.variables.size() < script_slots) return false;
    const auto& cursor = frame.cursor;
    scene.scenario_id = signed_operand(static_cast<std::uint8_t>(cursor.scenario_id));
    scene.flags = cursor.flags_01;
    scene.mode = cursor.mode;
    scene.staged_actor_slot = cursor.staged_actor_slot;
    scene.step = signed_operand(static_cast<std::uint8_t>(cursor.step));
    scene.sub_step = cursor.sub_step;
    scene.timer = cursor.timer;
    scene.last_encounter_steps = cursor.last_encounter_steps;
    std::copy_n(frame.variables.bytes, script_slots, scene.variables.begin());
    return true;
}

} // namespace bof3::transition
