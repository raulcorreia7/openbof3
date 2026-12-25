#pragma once

#include <bof3/assets/schema/types.hpp>

#include <cstdint>
#include <vector>

namespace bof3 {

// The world owns the active scene, including progress across field and battle transitions.
// An adapter may address a prefix of the script variables. Extra slots survive that handoff.
struct ScenarioState {
    i32 scenario_id{};
    u32 flags{};
    u32 mode{};
    u32 staged_actor_slot{};
    i32 step{};
    u32 sub_step{};
    u32 timer{};
    u32 last_encounter_steps{};
    std::vector<i32> variables;

    [[nodiscard]] bool operator==(const ScenarioState&) const = default;
};

} // namespace bof3
