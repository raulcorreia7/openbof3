#pragma once

#include <cstdint>
#include <vector>

namespace bof3 {

// The world owns the active scene, including progress across field and battle transitions.
// An adapter may address a prefix of the script variables. Extra slots survive that handoff.
struct ScenarioState {
    std::int32_t scenario_id{};
    std::uint32_t flags{};
    std::uint32_t mode{};
    std::uint32_t staged_actor_slot{};
    std::int32_t step{};
    std::uint32_t sub_step{};
    std::uint32_t timer{};
    std::uint32_t last_encounter_steps{};
    std::vector<std::int32_t> variables;

    [[nodiscard]] bool operator==(const ScenarioState&) const = default;
};

} // namespace bof3
