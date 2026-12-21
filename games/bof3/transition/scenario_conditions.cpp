#include "session_scenario_conditions.h"

namespace {
int test_flag(const unsigned char* bytes, unsigned bit, bof3::ScenarioConditions::BitTest test) noexcept {
    const auto index = static_cast<unsigned char>(bit);
    return test(bytes[index >> 3u], index);
}
} // namespace

int session_scenario_equal(unsigned record, unsigned scenario) {
    return session_scenario_conditions().scenario_equal(record, scenario);
}

int session_scenario_area_equal(unsigned record, unsigned area) {
    return session_scenario_conditions().area_equal(record, area);
}

int session_scenario_scene_flag(const unsigned char* row, unsigned bit) {
    return test_flag(row, bit, session_scenario_conditions().scene_flag);
}

int session_scenario_state_equal(unsigned record, unsigned state) {
    return session_scenario_conditions().state_equal(record, state);
}

int session_scenario_cell_type_equal(unsigned record, unsigned cell_type) {
    return session_scenario_conditions().cell_type_equal(record, cell_type);
}

int session_scenario_flag(unsigned record, unsigned flags) {
    return session_scenario_conditions().scenario_flag(record, flags);
}

int session_scenario_leader_equal(unsigned record, unsigned leader) {
    return session_scenario_conditions().leader_equal(record, leader);
}

int session_scenario_event_flag(const unsigned char* flags, unsigned bit) {
    return test_flag(flags, bit, session_scenario_conditions().event_flag);
}

int session_scenario_at_most(unsigned record, unsigned scenario) {
    return session_scenario_conditions().scenario_at_most(record, scenario);
}
