#pragma once

#ifdef __cplusplus
  #include <bof3/scenario_conditions.hpp>
const bof3::ScenarioConditions& session_scenario_conditions();

extern "C" {
#endif

int session_scenario_equal(unsigned record, unsigned scenario);
int session_scenario_area_equal(unsigned record, unsigned area);
int session_scenario_scene_flag(const unsigned char* row, unsigned bit);
int session_scenario_state_equal(unsigned record, unsigned state);
int session_scenario_cell_type_equal(unsigned record, unsigned cell_type);
int session_scenario_flag(unsigned record, unsigned flags);
int session_scenario_leader_equal(unsigned record, unsigned leader);
int session_scenario_event_flag(const unsigned char* flags, unsigned bit);
int session_scenario_at_most(unsigned record, unsigned scenario);

#ifdef __cplusplus
}
#endif
