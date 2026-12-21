#include <bof3/scenario_variables.hpp>

#include "session_scenario_variables.h"

int session_script_equal(unsigned slot, unsigned char current, unsigned char expected) {
    return session_scenario_variables().equal(slot, current, expected);
}

unsigned char session_script_assign(unsigned slot, unsigned char current, unsigned char value) {
    return static_cast<unsigned char>(session_scenario_variables().assign(slot, current, value));
}

unsigned char session_script_increment(unsigned slot, unsigned char current) {
    return static_cast<unsigned char>(session_scenario_variables().increment(slot, current));
}
