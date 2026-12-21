#include <bof3/types.hpp>

#include "session_scenario_conditions.h"

namespace {
bof3::i32 test_flag(const bof3::u8* bytes, bof3::u32 bit, bof3::ScenarioConditions::BitTest test) noexcept {
    const auto index = static_cast<bof3::u8>(bit);
    return test(bytes[index >> 3u], index);
}
} // namespace

bof3::i32 session_scenario_equal(bof3::u32 record, bof3::u32 scenario) {
    return session_scenario_conditions().scenario_equal(record, scenario);
}

bof3::i32 session_scenario_area_equal(bof3::u32 record, bof3::u32 area) {
    return session_scenario_conditions().area_equal(record, area);
}

bof3::i32 session_scenario_scene_flag(const bof3::u8* row, bof3::u32 bit) {
    return test_flag(row, bit, session_scenario_conditions().scene_flag);
}

bof3::i32 session_scenario_state_equal(bof3::u32 record, bof3::u32 state) {
    return session_scenario_conditions().state_equal(record, state);
}

bof3::i32 session_scenario_cell_type_equal(bof3::u32 record, bof3::u32 cell_type) {
    return session_scenario_conditions().cell_type_equal(record, cell_type);
}

bof3::i32 session_scenario_flag(bof3::u32 record, bof3::u32 flags) {
    return session_scenario_conditions().scenario_flag(record, flags);
}

bof3::i32 session_scenario_leader_equal(bof3::u32 record, bof3::u32 leader) {
    return session_scenario_conditions().leader_equal(record, leader);
}

bof3::i32 session_scenario_event_flag(const bof3::u8* flags, bof3::u32 bit) {
    return test_flag(flags, bit, session_scenario_conditions().event_flag);
}

bof3::i32 session_scenario_at_most(bof3::u32 record, bof3::u32 scenario) {
    return session_scenario_conditions().scenario_at_most(record, scenario);
}
