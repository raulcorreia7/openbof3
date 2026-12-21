#pragma once

#ifdef __cplusplus
namespace bof3 {
struct ScenarioVariables;
}
const bof3::ScenarioVariables& session_scenario_variables();

extern "C" {
#endif

int session_script_equal(unsigned slot, unsigned char current, unsigned char expected);
unsigned char session_script_assign(unsigned slot, unsigned char current, unsigned char value);
unsigned char session_script_increment(unsigned slot, unsigned char current);

#ifdef __cplusplus
}
#endif
