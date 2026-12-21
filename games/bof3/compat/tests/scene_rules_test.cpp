#include <bof3/scenario_variables.hpp>
#include <bof3/types.hpp>

#include "session_play_clock.h"
#include "session_scenario_conditions.h"
#include "session_scenario_variables.h"

const bof3::PlayClock& session_play_clock() {
    static constexpr bof3::PlayClock rules{};
    return rules;
}

const bof3::ScenarioConditions& session_scenario_conditions() {
    static constexpr bof3::ScenarioConditions rules{};
    return rules;
}

const bof3::ScenarioVariables& session_scenario_variables() {
    static constexpr bof3::ScenarioVariables rules{};
    return rules;
}

extern "C" bof3::i32 check_scene_rules();

int main() {
    return check_scene_rules();
}
